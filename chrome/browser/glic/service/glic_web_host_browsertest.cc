// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_web_host.h"

#include <optional>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/browser_ui/glic_modal.h"
#endif

namespace glic {
namespace {

class GlicWebHostBrowserTest : public GlicBrowserTest {
 public:
  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    if (!embedded_test_server()->Started()) {
      ASSERT_TRUE(embedded_test_server()->Start());
    }
  }

  GURL GetUrl(std::string_view host, std::string_view path) const {
    return embedded_test_server()->GetURL(host, path);
  }

  GlicInstanceImpl* GetSessionInstanceImpl(GlicWebDocumentSession* session) {
    return session && session->instance_id().has_value()
               ? coordinator().GetInstanceImplFor(*session->instance_id())
               : nullptr;
  }
};

class GlicWebHostBFCacheBrowserTest : public GlicWebHostBrowserTest {
 public:
  GlicWebHostBFCacheBrowserTest() {
    bfcache_feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 private:
  base::test::ScopedFeatureList bfcache_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicWebHostBrowserTest,
                       AttachAndDetach_DormantHostAndActiveModalState) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  ASSERT_OK(ActivateWindow(GetBrowser()));

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(session);

  GlicInstanceImpl* instance_impl = GetSessionInstanceImpl(session);
  ASSERT_TRUE(instance_impl);
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance_impl->GetWeakPtr();

  // `host_` stays dormant (hibernated) and no Side Panel / Floaty is showing.
  EXPECT_TRUE(instance_impl->IsHibernated());
  EXPECT_FALSE(instance_impl->IsShowing());
  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
  EXPECT_TRUE(instance_impl->HasAttachedWebTabs());
  ASSERT_OK(WaitForInstanceActive(instance_impl));
  EXPECT_TRUE(instance_impl->HasActiveWebTab());
  EXPECT_EQ(coordinator().GetActiveInstance(), instance_impl);

  // Switching focus to a second tab deactivates the web tab attachment.
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(CreateAndActivateTab(GetUrl("b.com", "/title2.html")));
  EXPECT_FALSE(session->IsActive());
  EXPECT_FALSE(instance_impl->HasActiveWebTab());

  // Switching back reactivates it without recording Glic panel activation
  // metrics, and showing a child `GlicModal` widget keeps
  // `BrowserActiveStateManager` (`ShouldPaintAsActive()`) active while the
  // modal has focus, whereas focusing another browser window deactivates it.
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(WaitForInstanceActive(instance_impl));
  histogram_tester.ExpectTotalCount("Glic.Instance.TimeSinceLastActive", 0);
#if !BUILDFLAG(IS_ANDROID)
  GlicModal::Params modal_params;
  modal_params.content_url = GetUrl("a.com", "/title2.html");
  std::unique_ptr<GlicModal> modal =
      GlicModal::Show(*web_tab, std::move(modal_params));
  ASSERT_TRUE(modal);
  session->SetActiveModal(std::move(modal));
  session->active_modal()->Activate();
  ASSERT_TRUE(
      content::WaitForLoadStop(session->active_modal()->GetWebContents()));
  EXPECT_TRUE(session->HasOpenModal());
  EXPECT_TRUE(session->IsActive());
  EXPECT_TRUE(instance_impl->HasActiveWebTab());
  EXPECT_EQ(coordinator().GetActiveInstance(), instance_impl);

  BrowserWindowInterface* browser2 = CreateAdditionalBrowserWindow();
  ASSERT_OK(ActivateWindow(browser2));
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance_impl->HasActiveWebTab(); }, false));

  session->ClearActiveModal();
  EXPECT_FALSE(session->HasOpenModal());
  ASSERT_OK(ActivateWindow(GetBrowser()));
  ASSERT_OK(WaitForInstanceActive(instance_impl));
#endif

  // Detaching the zero-state blank attachment schedules removal of the blank
  // instance.
  session->Detach();
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    SwitchWebTabConversation_ZeroStateRotationReuseAndTitlePreservation) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* shared_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(session);

  GlicInstanceImpl* blank_1 = GetSessionInstanceImpl(session);
  base::WeakPtr<GlicInstanceImpl> weak_blank_1 = blank_1->GetWeakPtr();
  ASSERT_TRUE(session->sharing_manager()->PinTabs({shared_tab->GetHandle()},
                                                  GlicPinTrigger::kTabPicker));

  // Rotating to a fresh zero-state conversation (`nullopt` ID) creates a new
  // blank instance, unpins uncommitted tabs from `blank_1`, and deletes it.
  ASSERT_TRUE(
      session->SwitchConversation(std::nullopt, std::nullopt, std::nullopt));
  GlicInstanceImpl* blank_2 = GetSessionInstanceImpl(session);
  EXPECT_NE(blank_2, blank_1);
  EXPECT_FALSE(blank_2->conversation_id().has_value());
  EXPECT_EQ(blank_2->GetSharingManagerInternal().GetNumPinnedTabs(), 0);
  ASSERT_OK(WaitForInstanceDeletion(weak_blank_1));
  EXPECT_FALSE(coordinator().IsTabPinnedToAnyInstance(shared_tab->GetHandle()));

  // Switching from a clean zero-state blank instance to `"conv-alpha"` reuses
  // `blank_2` in-place and sets its title and turn ID without waking `host_`.
  ASSERT_TRUE(
      session->SwitchConversation("conv-alpha", "Original Title", "turn-1"));
  EXPECT_EQ(GetSessionInstanceImpl(session), blank_2);
  EXPECT_EQ(blank_2->conversation_id(), "conv-alpha");
  EXPECT_EQ(blank_2->conversation_title(), "Original Title");
  EXPECT_EQ(blank_2->GetConversationInfo()->turn_id, "turn-1");
  EXPECT_TRUE(blank_2->IsHibernated());

  ASSERT_TRUE(session->sharing_manager()->PinTabs({shared_tab->GetHandle()},
                                                  GlicPinTrigger::kTabPicker));

  // Rotating to zero-state from a committed conversation creates `blank_3`
  // while preserving `"conv-alpha"` and its pinned tab in the background.
  ASSERT_TRUE(
      session->SwitchConversation(std::nullopt, std::nullopt, std::nullopt));
  GlicInstanceImpl* blank_3 = GetSessionInstanceImpl(session);
  base::WeakPtr<GlicInstanceImpl> weak_blank_3 = blank_3->GetWeakPtr();
  EXPECT_NE(blank_3, blank_2);
  EXPECT_EQ(blank_3->GetSharingManagerInternal().GetNumPinnedTabs(), 0);
  EXPECT_TRUE(
      blank_2->GetSharingManager()->IsTabPinned(shared_tab->GetHandle()));

  // Switching back to `"conv-alpha"` with an empty/nullopt title reuses
  // `blank_2`, preserves `"Original Title"` and its pinned tab, updates
  // `turn_id`, and cleans up `blank_3`.
  ASSERT_TRUE(
      session->SwitchConversation("conv-alpha", std::nullopt, "turn-2"));
  EXPECT_EQ(GetSessionInstanceImpl(session), blank_2);
  EXPECT_EQ(blank_2->conversation_title(), "Original Title");
  EXPECT_EQ(blank_2->GetConversationInfo()->turn_id, "turn-2");
  EXPECT_TRUE(
      blank_2->GetSharingManager()->IsTabPinned(shared_tab->GetHandle()));
  EXPECT_TRUE(blank_2->IsHibernated());
  ASSERT_OK(WaitForInstanceDeletion(weak_blank_3));
}

IN_PROC_BROWSER_TEST_F(GlicWebHostBrowserTest,
                       SwitchWebTabConversation_DoesNotMutateSidePanel) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * sp_instance_1,
                       OpenGlicForTab(web_tab));
  RegisterConversation(sp_instance_1, "conv-sp-1");

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame(), "conv-sp-1");
  ASSERT_TRUE(session);
  EXPECT_EQ(GetSessionInstanceImpl(session), sp_instance_1);

  // Switching conversation on the Gemini Web tab rebinds `session` to a new
  // dormant instance without auto-switching or closing the Side Panel.
  ASSERT_TRUE(
      session->SwitchConversation("conv-sp-2", "Panel Title 2", std::nullopt));
  GlicInstanceImpl* web_instance_2 = GetSessionInstanceImpl(session);
  EXPECT_NE(web_instance_2, sp_instance_1);
  EXPECT_EQ(web_instance_2->conversation_id(), "conv-sp-2");
  EXPECT_TRUE(web_instance_2->IsHibernated());
  EXPECT_FALSE(web_instance_2->IsShowing());
  EXPECT_EQ(GetInstanceForTab(web_tab), sp_instance_1);
  EXPECT_TRUE(sp_instance_1->IsShowing());
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    SameTabSidePanelPrecedence_SidePanelWinsWhileOpenAndRestoresWebTabOnClose) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* other_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame(), "conv-web");
  ASSERT_TRUE(session);
  GlicInstanceImpl* web_instance = GetSessionInstanceImpl(session);
  ASSERT_TRUE(web_instance);
  ASSERT_OK(WaitForInstanceActive(web_instance));
  EXPECT_TRUE(web_instance->HasActiveWebTab());
  EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);

  // 1. Opening Side Panel on `web_tab` initially binds `web_instance`; closing
  // it restores `HasActiveWebTab()` and keeps `web_instance` active past the
  // 30ms embedder deactivation timer.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * same_sp_instance,
                       OpenGlicForTab(web_tab));
  EXPECT_EQ(same_sp_instance, web_instance);
  EXPECT_FALSE(session->IsActive());
  EXPECT_FALSE(web_instance->HasActiveWebTab());
  EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);

  ASSERT_OK(CloseGlicForTabAndWait(web_tab));
  ASSERT_OK(WaitForGlicClose());
  EXPECT_TRUE(session->IsActive());
  EXPECT_TRUE(web_instance->HasActiveWebTab());
  EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() {
        return web_instance->is_foreground_embedder_timer_running_for_testing();
      },
      false));
  EXPECT_TRUE(web_instance->IsActive());
  EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);

  // 2. Re-open Side Panel on `web_tab` and switch the Side Panel to a different
  // conversation `"conv-sp"` while `session` remains bound to `web_instance`
  // (`"conv-web"`). Side Panel's `sp_instance` must win `active_instance_`.
  ASSERT_OK_AND_ASSIGN(same_sp_instance, OpenGlicForTab(web_tab));
  ASSERT_EQ(same_sp_instance, web_instance);

  auto sp_conv_info = mojom::ConversationInfo::New();
  sp_conv_info->conversation_id = "conv-sp";
  sp_conv_info->conversation_title = "Side Panel Conversation";
  base::RunLoop switch_wait;
  web_instance->SwitchConversation(
      ShowOptions::ForSidePanel(*web_tab), std::move(sp_conv_info),
      base::BindLambdaForTesting(
          [&](std::optional<mojom::SwitchConversationErrorReason> error) {
            EXPECT_FALSE(error.has_value());
            switch_wait.Quit();
          }));
  switch_wait.Run();

  GlicInstanceImpl* sp_instance = GetInstanceForTab(web_tab);
  ASSERT_TRUE(sp_instance);
  ASSERT_NE(sp_instance, web_instance);
  PreventDeletionOnClose(sp_instance, "conv-sp");

  EXPECT_EQ(GetSessionInstanceImpl(session), web_instance);
  EXPECT_FALSE(session->IsActive());
  EXPECT_FALSE(web_instance->HasActiveWebTab());
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return web_instance->IsActive(); }, false));
  ASSERT_OK(WaitForInstanceActive(sp_instance));
  EXPECT_EQ(coordinator().GetActiveInstance(), sp_instance);

  // Switching to `other_tab` and back to `web_tab` while Side Panel is open on
  // `web_tab`.
  GetTabListInterface()->ActivateTab(other_tab->GetHandle());
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return sp_instance->IsActive(); }, false));
  ASSERT_OK(RunUntilEqual<GlicInstance*>(
      [&]() { return coordinator().GetActiveInstance(); }, nullptr));

  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  auto* sp_coordinator = GlicSidePanelCoordinator::GetForTab(web_tab);
  ASSERT_TRUE(sp_coordinator);
  if (sp_coordinator->SupportsPeek()) {
    // On Android phones, switching back re-opens the bottom sheet in `kPeek`
    // (minimized with no active embedder), so the visible Gemini Web tab stays
    // active until the user re-expands the sheet to `kShown`.
    ASSERT_OK(
        WaitForSidePanelState(web_tab, GlicSidePanelCoordinator::State::kPeek));
    ASSERT_OK(WaitForInstanceActive(web_instance));
    EXPECT_TRUE(session->IsActive());
    EXPECT_TRUE(web_instance->HasActiveWebTab());
    EXPECT_FALSE(sp_instance->IsActive());
    EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);

    ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * reopened_sp_instance,
                         OpenGlicForTab(web_tab));
    ASSERT_EQ(reopened_sp_instance, sp_instance);
    ASSERT_OK(WaitForSidePanelState(web_tab,
                                    GlicSidePanelCoordinator::State::kShown));
    ASSERT_OK(WaitForInstanceActive(sp_instance));
    EXPECT_FALSE(session->IsActive());
    EXPECT_FALSE(web_instance->HasActiveWebTab());
    ASSERT_OK(
        RunUntilEqual<bool>([&]() { return web_instance->IsActive(); }, false));
    EXPECT_EQ(coordinator().GetActiveInstance(), sp_instance);
  } else {
    ASSERT_OK(WaitForInstanceActive(sp_instance));
    EXPECT_FALSE(session->IsActive());
    EXPECT_FALSE(web_instance->HasActiveWebTab());
    EXPECT_FALSE(web_instance->IsActive());
    EXPECT_EQ(coordinator().GetActiveInstance(), sp_instance);
  }

  // Closing Side Panel on `web_tab` restores activation to `web_instance`, and
  // `web_instance` stays active after `sp_instance`'s deactivation timer fires.
  ASSERT_OK(CloseGlicForTabAndWait(web_tab));
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return sp_instance->IsShowing(); }, false));
  EXPECT_TRUE(session->IsActive());
  EXPECT_TRUE(web_instance->HasActiveWebTab());
  EXPECT_TRUE(web_instance->IsActive());
  EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() {
        return sp_instance->is_foreground_embedder_timer_running_for_testing();
      },
      false));
  EXPECT_FALSE(sp_instance->IsActive());
  EXPECT_TRUE(web_instance->IsActive());
  EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);
}

IN_PROC_BROWSER_TEST_F(GlicWebHostBrowserTest,
                       RegisterWebTabConversation_FirstTurnAndDuplicateRebind) {
  tabs::TabInterface* web_tab_1 = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab_1, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* tab_a =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  tabs::TabInterface* tab_b =
      CreateBackgroundTab(GetUrl("c.com", "/title3.html"));
  tabs::TabInterface* web_tab_2 =
      CreateBackgroundTab(GetUrl("a.com", "/title1.html"));

  // 1. First-turn registration on an unclaimed blank instance keeps pins.
  GetTabListInterface()->ActivateTab(web_tab_1->GetHandle());
  GlicWebDocumentSession* session_1 =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab_1->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(session_1);
  GlicInstanceImpl* inst_existing = GetSessionInstanceImpl(session_1);
  ASSERT_TRUE(session_1->sharing_manager()->PinTabs(
      {tab_a->GetHandle()}, GlicPinTrigger::kTabPicker));

  ASSERT_TRUE(
      session_1->RegisterConversation("conv-shared", "Existing Title", "t1"));
  EXPECT_EQ(GetSessionInstanceImpl(session_1), inst_existing);
  EXPECT_EQ(inst_existing->conversation_id(), "conv-shared");
  EXPECT_EQ(inst_existing->conversation_title(), "Existing Title");
  EXPECT_TRUE(
      inst_existing->GetSharingManager()->IsTabPinned(tab_a->GetHandle()));

  // 2. Detach `session_1` so `inst_existing` is dormant with 0 attached web
  // tabs, then register the same `conversation_id` from a second blank
  // instance: it must rebind onto `inst_existing` without merging `tab_b`,
  // preserve `Existing Title` when title is nullopt, and clean up the blank
  // instance (unpinning `tab_b`).
  session_1->Detach();
  EXPECT_FALSE(inst_existing->HasAttachedWebTabs());
  EXPECT_FALSE(inst_existing->HasEmbedders());

  GetTabListInterface()->ActivateTab(web_tab_2->GetHandle());
  GlicWebDocumentSession* session_2 =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab_2->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(session_2);
  GlicInstanceImpl* inst_blank = GetSessionInstanceImpl(session_2);
  base::WeakPtr<GlicInstanceImpl> weak_blank = inst_blank->GetWeakPtr();
  EXPECT_NE(inst_blank, inst_existing);
  ASSERT_TRUE(session_2->sharing_manager()->PinTabs(
      {tab_b->GetHandle()}, GlicPinTrigger::kTabPicker));

  ASSERT_TRUE(
      session_2->RegisterConversation("conv-shared", std::nullopt, "t2"));
  EXPECT_EQ(GetSessionInstanceImpl(session_2), inst_existing);
  EXPECT_FALSE(inst_existing->HasEmbedders());
  EXPECT_EQ(inst_existing->conversation_title(), "Existing Title");
  EXPECT_EQ(inst_existing->GetConversationInfo()->turn_id, "t2");
  EXPECT_TRUE(
      inst_existing->GetSharingManager()->IsTabPinned(tab_a->GetHandle()));
  EXPECT_FALSE(
      inst_existing->GetSharingManager()->IsTabPinned(tab_b->GetHandle()));
  ASSERT_OK(WaitForInstanceDeletion(weak_blank));
  EXPECT_FALSE(coordinator().IsTabPinnedToAnyInstance(tab_b->GetHandle()));
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    CrossOriginNavigationOfPinnedTab_StaysPinnedWhileWebTabAttached) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* shared_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title1.html"));
  tabs::TabInterface* anchor_tab =
      CreateBackgroundTab(GetUrl("d.com", "/title1.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame(), "conv-pin-origin");
  ASSERT_TRUE(session);
  GlicInstanceImpl* instance = GetSessionInstanceImpl(session);
  EXPECT_FALSE(instance->IsShowing());
  EXPECT_TRUE(instance->HasAttachedWebTabs());

  ASSERT_TRUE(session->sharing_manager()->PinTabs(
      {shared_tab->GetHandle(), anchor_tab->GetHandle()},
      GlicPinTrigger::kTabPicker));

  // Cross-origin navigation of `shared_tab` must NOT auto-unpin while `web_tab`
  // is attached, even though `host_` is dormant (`IsShowing() == false`).
  NavigateTab(*shared_tab, GetUrl("c.com", "/title2.html"));
  EXPECT_TRUE(
      instance->GetSharingManager()->IsTabPinned(shared_tab->GetHandle()));

  // Once all web tabs detach (and no Side Panel / Floaty is showing),
  // cross-origin navigation auto-unpins as usual.
  session->Detach();
  EXPECT_FALSE(instance->HasAttachedWebTabs());
  NavigateTab(*shared_tab, GetUrl("e.com", "/title3.html"));
  EXPECT_FALSE(
      instance->GetSharingManager()->IsTabPinned(shared_tab->GetHandle()));
}

IN_PROC_BROWSER_TEST_F(GlicWebHostBrowserTest,
                       GetBoundTabsAndActivateTabWithConversation) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* other_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame(), "conv-activate");
  ASSERT_TRUE(session);
  GlicInstanceImpl* instance = GetSessionInstanceImpl(session);

  EXPECT_THAT(instance->GetBoundTabs(), testing::ElementsAre(web_tab));
  EXPECT_THAT(instance->GetWebTabHandles(),
              testing::ElementsAre(web_tab->GetHandle()));

  // Switch away to `other_tab`, then verify `ActivateTabWithConversation`
  // focuses `web_tab` via `GetBoundTabs()`.
  GetTabListInterface()->ActivateTab(other_tab->GetHandle());
  ASSERT_EQ(GetTabListInterface()->GetActiveTab(), other_tab);

  EXPECT_EQ(coordinator().ActivateTabWithConversation("conv-activate"),
            GlicInstanceCoordinator::ActivateTabResult::kSuccess);
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), web_tab);
}

IN_PROC_BROWSER_TEST_F(GlicWebHostBFCacheBrowserTest,
                       CrossDocumentAndBFCacheNavigation_DetachesImmediately) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* anchor_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));

  content::RenderFrameHostWrapper rfh_a(
      web_tab->GetContents()->GetPrimaryMainFrame());
  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(rfh_a.get(), "conv-bfc");
  ASSERT_TRUE(session);
  GlicInstanceImpl* instance = GetSessionInstanceImpl(session);
  ASSERT_TRUE(session->sharing_manager()->PinTabs({anchor_tab->GetHandle()},
                                                  GlicPinTrigger::kTabPicker));
  ASSERT_OK(WaitForInstanceActive(instance));

  // Cross-site navigation places `rfh_a` in BFCache and detaches the web host
  // immediately so `HasAttachedWebTabs()` and `HasActiveWebTab()` become false.
  NavigateTab(*web_tab, GetUrl("c.com", "/title3.html"));
  EXPECT_FALSE(instance->HasAttachedWebTabs());
  EXPECT_FALSE(instance->HasActiveWebTab());
  ASSERT_FALSE(rfh_a.IsDestroyed());
  ASSERT_EQ(rfh_a->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  // Navigating back restores `rfh_a` from BFCache; `GlicWebDocumentSession`
  // automatically re-attaches to `last_conversation_id_` ("conv-bfc") without
  // needing an explicit C++ call.
  ASSERT_TRUE(content::HistoryGoBack(web_tab->GetContents()));
  ASSERT_FALSE(rfh_a.IsDestroyed());
  ASSERT_EQ(web_tab->GetContents()->GetPrimaryMainFrame(), rfh_a.get());
  GlicWebDocumentSession* restored_session =
      GlicWebDocumentSession::GetForCurrentDocument(rfh_a.get());
  ASSERT_TRUE(restored_session);
  EXPECT_TRUE(restored_session->IsAttached());
  EXPECT_EQ(GetSessionInstanceImpl(restored_session), instance);
  EXPECT_EQ(restored_session->conversation_id(), "conv-bfc");
  ASSERT_OK(WaitForInstanceActive(instance));
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBFCacheBrowserTest,
    ZeroStateBFCacheNavigation_KeepsBlankInstanceForBackgroundUnpinAndReassociates) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* same_origin_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  tabs::TabInterface* cross_origin_tab =
      CreateBackgroundTab(GetUrl("d.com", "/title1.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));

  content::RenderFrameHostWrapper rfh_a(
      web_tab->GetContents()->GetPrimaryMainFrame());
  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(rfh_a.get());
  ASSERT_TRUE(session);
  GlicInstanceImpl* blank_instance = GetSessionInstanceImpl(session);
  base::WeakPtr<GlicInstanceImpl> weak_blank = blank_instance->GetWeakPtr();
  ASSERT_TRUE(session->sharing_manager()->PinTabs(
      {same_origin_tab->GetHandle(), cross_origin_tab->GetHandle()},
      GlicPinTrigger::kTabPicker));
  ASSERT_OK(WaitForInstanceActive(blank_instance));

  // Navigating away detaches immediately so active-instance sharing indicators
  // turn off and `HasEngagedGlicSurface()` becomes false.
  NavigateTab(*web_tab, GetUrl("c.com", "/title3.html"));
  EXPECT_FALSE(coordinator().active_instance_sharing_manager().IsTabPinned(
      same_origin_tab->GetHandle()));
  EXPECT_FALSE(coordinator().active_instance_sharing_manager().IsTabPinned(
      cross_origin_tab->GetHandle()));
  ASSERT_FALSE(rfh_a.IsDestroyed());
  ASSERT_EQ(rfh_a->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  // While `rfh_a` resides in BFCache, the blank instance stays alive with
  // `!HasAttachedWebTabs()`, allowing existing background cross-origin
  // unpinning (`OnTabChangedOrigin`) to run normally.
  ASSERT_TRUE(weak_blank);
  EXPECT_FALSE(weak_blank->HasAttachedWebTabs());
  EXPECT_FALSE(weak_blank->HasActiveWebTab());
  EXPECT_NE(coordinator().GetActiveInstance(), weak_blank.get());
  EXPECT_TRUE(weak_blank->GetSharingManager()->IsTabPinned(
      same_origin_tab->GetHandle()));
  EXPECT_TRUE(weak_blank->GetSharingManager()->IsTabPinned(
      cross_origin_tab->GetHandle()));

  // Navigate `cross_origin_tab` to a different origin (and even back to its
  // original origin) while `web_tab` is in BFCache: background auto-unpinning
  // removes it immediately.
  NavigateTab(*cross_origin_tab, GetUrl("e.com", "/title2.html"));
  EXPECT_FALSE(weak_blank->GetSharingManager()->IsTabPinned(
      cross_origin_tab->GetHandle()));
  EXPECT_TRUE(weak_blank->GetSharingManager()->IsTabPinned(
      same_origin_tab->GetHandle()));
  NavigateTab(*cross_origin_tab, GetUrl("d.com", "/title1.html"));

  // Navigating Back restores `rfh_a` from BFCache and reassociates it with the
  // same blank instance, preserving `same_origin_tab` while keeping
  // `cross_origin_tab` unpinned.
  ASSERT_TRUE(content::HistoryGoBack(web_tab->GetContents()));
  ASSERT_FALSE(rfh_a.IsDestroyed());
  ASSERT_EQ(web_tab->GetContents()->GetPrimaryMainFrame(), rfh_a.get());
  GlicWebDocumentSession* restored_session =
      GlicWebDocumentSession::GetForCurrentDocument(rfh_a.get());
  ASSERT_TRUE(restored_session);
  EXPECT_TRUE(restored_session->IsAttached());
  EXPECT_EQ(GetSessionInstanceImpl(restored_session), weak_blank.get());
  ASSERT_TRUE(restored_session->sharing_manager());
  EXPECT_TRUE(restored_session->sharing_manager()->IsTabPinned(
      same_origin_tab->GetHandle()));
  EXPECT_FALSE(restored_session->sharing_manager()->IsTabPinned(
      cross_origin_tab->GetHandle()));
  ASSERT_OK(WaitForInstanceActive(weak_blank.get()));
}

IN_PROC_BROWSER_TEST_F(GlicWebHostBFCacheBrowserTest,
                       ZeroStateBFCacheEviction_CleansUpCachedBlankInstance) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* shared_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));

  content::RenderFrameHostWrapper rfh_a(
      web_tab->GetContents()->GetPrimaryMainFrame());
  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(rfh_a.get());
  ASSERT_TRUE(session);
  GlicInstanceImpl* blank_instance = GetSessionInstanceImpl(session);
  base::WeakPtr<GlicInstanceImpl> weak_blank = blank_instance->GetWeakPtr();
  ASSERT_TRUE(session->sharing_manager()->PinTabs({shared_tab->GetHandle()},
                                                  GlicPinTrigger::kTabPicker));

  NavigateTab(*web_tab, GetUrl("c.com", "/title3.html"));
  ASSERT_FALSE(rfh_a.IsDestroyed());
  ASSERT_EQ(rfh_a->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);
  ASSERT_TRUE(weak_blank);
  EXPECT_TRUE(coordinator().IsTabPinnedToAnyInstance(shared_tab->GetHandle()));
  // Evicting `rfh_a` from BFCache releases the cached blank instance and
  // unpins its tabs instead of leaking it.
  web_tab->GetContents()->GetController().GetBackForwardCache().Flush();
  ASSERT_TRUE(rfh_a.WaitUntilRenderFrameDeleted());

  EXPECT_FALSE(coordinator().IsTabPinnedToAnyInstance(shared_tab->GetHandle()));
  ASSERT_OK(WaitForInstanceDeletion(weak_blank));
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBFCacheBrowserTest,
    ZeroStateBFCacheCommittedBySidePanel_DoesNotReassociateZeroStateDom) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));

  content::RenderFrameHostWrapper rfh_a(
      web_tab->GetContents()->GetPrimaryMainFrame());
  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(rfh_a.get());
  ASSERT_TRUE(session);
  GlicInstanceImpl* shared_instance = GetSessionInstanceImpl(session);
  ASSERT_TRUE(shared_instance);

  // Open Side Panel on `web_tab` so it shares `shared_instance`.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * sp_instance, OpenGlicForTab(web_tab));
  ASSERT_EQ(sp_instance, shared_instance);

  // Navigate `web_tab` away (into BFCache) and commit `shared_instance` via
  // Side Panel while `rfh_a` is cached in zero-state.
  NavigateTab(*web_tab, GetUrl("c.com", "/title3.html"));
  ASSERT_FALSE(rfh_a.IsDestroyed());
  ASSERT_EQ(rfh_a->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);
  RegisterConversation(shared_instance, "conv-sp-committed");
  ASSERT_EQ(shared_instance->conversation_id(), "conv-sp-committed");

  ASSERT_TRUE(content::HistoryGoBack(web_tab->GetContents()));
  ASSERT_FALSE(rfh_a.IsDestroyed());
  ASSERT_EQ(web_tab->GetContents()->GetPrimaryMainFrame(), rfh_a.get());
  GlicWebDocumentSession* restored_session =
      GlicWebDocumentSession::GetForCurrentDocument(rfh_a.get());
  ASSERT_TRUE(restored_session);
  EXPECT_TRUE(restored_session->IsAttached());
  EXPECT_NE(GetSessionInstanceImpl(restored_session), shared_instance);
  EXPECT_FALSE(restored_session->conversation_id().has_value());
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    ZeroStateCrossDocumentNavigationWithoutBFCache_CleansUpBlankInstanceImmediately) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* shared_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));

  content::DisableBackForwardCacheForTesting(
      web_tab->GetContents(),
      content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  content::RenderFrameHostWrapper rfh_a(
      web_tab->GetContents()->GetPrimaryMainFrame());
  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(rfh_a.get());
  ASSERT_TRUE(session);
  GlicInstanceImpl* blank_instance = GetSessionInstanceImpl(session);
  base::WeakPtr<GlicInstanceImpl> weak_blank = blank_instance->GetWeakPtr();
  ASSERT_TRUE(session->sharing_manager()->PinTabs({shared_tab->GetHandle()},
                                                  GlicPinTrigger::kTabPicker));

  NavigateTab(*web_tab, GetUrl("c.com", "/title3.html"));
  ASSERT_TRUE(rfh_a.WaitUntilRenderFrameDeleted());
  EXPECT_FALSE(coordinator().IsTabPinnedToAnyInstance(shared_tab->GetHandle()));
  ASSERT_OK(WaitForInstanceDeletion(weak_blank));
}

IN_PROC_BROWSER_TEST_F(GlicWebHostBrowserTest,
                       MoveTabBetweenWindows_RebindsWindowActivation) {
  SKIP_TEST_FOR_NON_DESKTOP_ANDROID();
  BrowserWindowInterface* browser1 = GetBrowser();
  tabs::TabInterface* bg_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*bg_tab, GetUrl("a.com", "/title1.html"));

  tabs::TabInterface* web_tab =
      CreateAndActivateTab(GetUrl("b.com", "/title2.html"));
  ASSERT_OK(ActivateWindow(browser1));

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame(), "conv-drag");
  ASSERT_TRUE(session);
  GlicInstanceImpl* instance = GetSessionInstanceImpl(session);
  ASSERT_OK(WaitForInstanceActive(instance));

  BrowserWindowInterface* browser2 = CreateAdditionalBrowserWindow();
  auto* tab_list2 = TabListInterface::From(browser2);

  GetTabListInterface()->MoveTabToWindow(web_tab->GetHandle(),
                                         browser2->GetSessionID(), 1);
  tab_list2->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(browser2));

  ASSERT_OK(WaitForInstanceActive(instance));
  EXPECT_TRUE(session->IsAttached());
  EXPECT_TRUE(session->IsActive());

  // Activating `browser1` now deactivates `web_tab` in `browser2`, proving the
  // window activation subscription moved from `browser1` to `browser2`.
  ASSERT_OK(ActivateWindow(browser1));
  ASSERT_OK(RunUntilEqual<bool>([&]() { return instance->HasActiveWebTab(); },
                                false));
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    InstanceRemoval_NotifiesWillBeDestroyedBeforeSharingManagerTeardown) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* shared_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame(), "conv-teardown");
  ASSERT_TRUE(session);
  ASSERT_TRUE(session->instance_id().has_value());
  InstanceId instance_id = *session->instance_id();

  // Hold a subscription to `GlicSharingManager` and reset it inside
  // `AddInstanceChangedCallback` when `is_attached == false` to verify
  // `WillBeDestroyed` fires while `sharing_manager_coordinator_` is still live.
  GlicInstanceImpl* instance = coordinator().GetInstanceImplFor(instance_id);
  ASSERT_TRUE(instance);
  base::CallbackListSubscription pin_sub =
      instance->GetSharingManagerInternal().AddPinnedTabsChangedCallback(
          base::DoNothing());
  bool saw_detached = false;
  base::CallbackListSubscription instance_sub =
      session->AddInstanceChangedCallback(
          base::BindLambdaForTesting([&](bool is_attached) {
            if (!is_attached) {
              saw_detached = true;
              pin_sub = {};
            }
          }));
  ASSERT_TRUE(session->sharing_manager()->PinTabs({shared_tab->GetHandle()},
                                                  GlicPinTrigger::kTabPicker));

  coordinator().RemoveInstance(instance_id, InstanceRemovalReason::kArchived);
  EXPECT_TRUE(saw_detached);
  EXPECT_FALSE(session->IsAttached());
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    EnsureForCurrentDocument_RejectsIncognitoAndDisabledProfiles) {
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* incognito_browser =
      PlatformBrowserTest::CreateIncognitoBrowser();
  tabs::TabInterface* incognito_tab =
      TabListInterface::From(incognito_browser)->GetActiveTab();
  NavigateTab(*incognito_tab, GetUrl("a.com", "/title1.html"));
  content::RenderFrameHost* incognito_rfh =
      incognito_tab->GetContents()->GetPrimaryMainFrame();

  EXPECT_EQ(GlicWebDocumentSession::EnsureForCurrentDocument(incognito_rfh),
            nullptr);
  EXPECT_EQ(GlicWebDocumentSession::GetForCurrentDocument(incognito_rfh),
            nullptr);
#endif

  // Disabling Glic capability at runtime rejects new attachments and detaches
  // any pre-existing session on next access.
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  content::RenderFrameHost* web_rfh =
      web_tab->GetContents()->GetPrimaryMainFrame();
  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(web_rfh, "conv-enabled");
  ASSERT_TRUE(session);
  EXPECT_TRUE(session->IsAttached());

  GlicTestEnvironment::GetService(GetProfile())
      ->SetModelExecutionCapability(false);
  ASSERT_FALSE(GlicEnabling::IsEnabledForProfile(GetProfile()));

  EXPECT_FALSE(
      session->SwitchConversation("conv-other", std::nullopt, std::nullopt));
  EXPECT_FALSE(session->IsAttached());
  EXPECT_EQ(GlicWebDocumentSession::EnsureForCurrentDocument(web_rfh), nullptr);
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    SidePanelOnWebTab_DoesNotSelfPinAndCleansUpDetachedBlankInstance) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* shared_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(session);
  GlicInstanceImpl* blank_1 = GetSessionInstanceImpl(session);

  // Opening Glic Side Panel on `web_tab` resolves to `blank_1` without
  // self-pinning `web_tab` to its own conversation.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * sp_instance, OpenGlicForTab(web_tab));
  EXPECT_EQ(sp_instance, blank_1);
  EXPECT_FALSE(blank_1->GetSharingManager()->IsTabPinned(web_tab->GetHandle()));
  ASSERT_OK(CloseGlicForTabAndWait(web_tab));
  ASSERT_OK(WaitForGlicClose());

  // Rotate `session` to a fresh blank web-tab-only instance (no embedders), pin
  // `shared_tab`, then rotate to `"conv-next"`: the detached blank instance
  // immediately unpins `shared_tab` and is deleted.
  ASSERT_TRUE(
      session->SwitchConversation(std::nullopt, std::nullopt, std::nullopt));
  GlicInstanceImpl* blank_2 = GetSessionInstanceImpl(session);
  ASSERT_NE(blank_2, blank_1);
  base::WeakPtr<GlicInstanceImpl> weak_blank_2 = blank_2->GetWeakPtr();
  ASSERT_TRUE(session->sharing_manager()->PinTabs({shared_tab->GetHandle()},
                                                  GlicPinTrigger::kTabPicker));

  ASSERT_TRUE(session->SwitchConversation("conv-next", "Next", std::nullopt));
  ASSERT_OK(WaitForInstanceDeletion(weak_blank_2));
  EXPECT_FALSE(coordinator().IsTabPinnedToAnyInstance(shared_tab->GetHandle()));

  // Deleting `GlicWebDocumentSession` while attached fires
  // `AddInstanceChangedCallback(false)` synchronously.
  bool saw_detached_on_delete = false;
  base::CallbackListSubscription sub = session->AddInstanceChangedCallback(
      base::BindLambdaForTesting([&](bool is_attached) {
        if (!is_attached) {
          saw_detached_on_delete = true;
        }
      }));
  GlicWebDocumentSession::DeleteForCurrentDocument(
      web_tab->GetContents()->GetPrimaryMainFrame());
  EXPECT_TRUE(saw_detached_on_delete);
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    AddPinCandidatesChangedCallback_NotifiesWhenAttachedAndEmptyWhenDetached) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame(),
          "conv-pin-candidate-cb");
  ASSERT_TRUE(session);
  ASSERT_TRUE(session->IsAttached());

  int callback_count = 0;
  base::CallbackListSubscription sub = session->AddPinCandidatesChangedCallback(
      base::BindLambdaForTesting([&]() { ++callback_count; }));
  EXPECT_TRUE(sub);

  CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  ASSERT_OK(RunUntilEqual<bool>([&]() { return callback_count >= 1; }, true));

  sub = {};
  session->Detach();
  ASSERT_FALSE(session->IsAttached());

  base::CallbackListSubscription detached_sub =
      session->AddPinCandidatesChangedCallback(base::DoNothing());
  EXPECT_FALSE(detached_sub);
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicWebHostBrowserTest,
                       DormantWebTab_ExcludedFromFloatyRecency) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* other_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame(), "conv-web-floaty");
  ASSERT_TRUE(session);
  GlicInstanceImpl* web_instance = GetSessionInstanceImpl(session);
  ASSERT_OK(WaitForInstanceActive(web_instance));
  EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);

  // Switch away so `web_instance` becomes inactive, then open Floaty: Floaty
  // must NOT reuse the dormant web-tab instance (Floaty recency only tracks
  // `last_active_floaty_instance_`).
  GetTabListInterface()->ActivateTab(other_tab->GetHandle());
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return web_instance->IsActive(); }, false));

  coordinator().Toggle(/*browser=*/nullptr, /*prevent_close=*/true,
                       mojom::InvocationSource::kTopChromeButton);
  GlicInstanceImpl* floaty_instance =
      static_cast<GlicInstanceImpl*>(coordinator().GetActiveInstance());
  ASSERT_TRUE(floaty_instance);
  ASSERT_TRUE(floaty_instance->IsDetached());
  EXPECT_NE(floaty_instance, web_instance);

  // Focusing the browser window on `web_tab` transitions `GetActiveInstance()`
  // cleanly back to `web_instance`.
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));
  ASSERT_OK(RunUntilEqual<GlicInstance*>(
      [&]() { return coordinator().GetActiveInstance(); }, web_instance));
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    DetachedSidePanel_SetsLastActiveFloatyAndReusesOnReopen) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*tab, GetUrl("a.com", "/title1.html"));
  ASSERT_OK(ActivateWindow(GetBrowser()));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForTab(tab));
  ASSERT_OK(WaitForInstanceActive(instance));
  EXPECT_EQ(coordinator().GetActiveInstance(), instance);

  // Detaching the already-active Side Panel into Floaty must record
  // `last_active_floaty_instance_` even though `active_instance_` was already
  // `instance`.
  instance->Detach(*tab);
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return instance->IsDetached(); }, true));

  coordinator().CloseFloatingPanel();
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return instance->IsDetached(); }, false));

  coordinator().Toggle(/*browser=*/nullptr, /*prevent_close=*/true,
                       mojom::InvocationSource::kOsHotkey);
  ASSERT_OK(RunUntilEqual<GlicInstanceImpl*>(
      [&]() { return coordinator().GetInstanceWithFloaty(); }, instance));

  // Re-attaching Floaty back to Side Panel must clear
  // `last_active_floaty_instance_` so a subsequent Floaty toggle creates a new
  // Floaty instance rather than pulling `instance` back out of Side Panel.
  instance->Attach(tab->GetHandle());
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return instance->IsDetached(); }, false));
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->IsShowingInSidePanel(*tab); }, true));

  coordinator().Toggle(/*browser=*/nullptr, /*prevent_close=*/true,
                       mojom::InvocationSource::kOsHotkey);
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return coordinator().GetInstanceWithFloaty() != nullptr; },
      true));
  EXPECT_NE(coordinator().GetInstanceWithFloaty(), instance);
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    InactiveSidePanel_ClosingFloatyAndReactivatingUpdatesWebHost) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  ASSERT_OK(ActivateWindow(GetBrowser()));

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame(), "conv-web-inactive");
  ASSERT_TRUE(session);
  GlicInstanceImpl* web_instance = GetSessionInstanceImpl(session);
  ASSERT_OK(WaitForInstanceActive(web_instance));

  // Open Side Panel on `web_tab`, switch it to a different conversation, then
  // detach it to Floaty while `web_tab` retains an inactive Side Panel view
  // (`kShown`).
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * same_sp, OpenGlicForTab(web_tab));
  ASSERT_EQ(same_sp, web_instance);
  auto sp_conv_info = mojom::ConversationInfo::New();
  sp_conv_info->conversation_id = "conv-sp-inactive";
  sp_conv_info->conversation_title = "Side Panel";
  base::RunLoop switch_wait;
  web_instance->SwitchConversation(
      ShowOptions::ForSidePanel(*web_tab), std::move(sp_conv_info),
      base::BindLambdaForTesting(
          [&](std::optional<mojom::SwitchConversationErrorReason> error) {
            EXPECT_FALSE(error.has_value());
            switch_wait.Quit();
          }));
  switch_wait.Run();

  GlicInstanceImpl* sp_instance = GetInstanceForTab(web_tab);
  ASSERT_TRUE(sp_instance);
  ASSERT_NE(sp_instance, web_instance);
  PreventDeletionOnClose(sp_instance, "conv-sp-inactive");
  ASSERT_OK(WaitForInstanceActive(sp_instance));
  EXPECT_FALSE(session->IsActive());

  // Show `sp_instance` in Floaty without closing `web_tab`'s Side Panel entry,
  // leaving an inactive `GlicInactiveSidePanelUi` placeholder in `kShown`.
  sp_instance->Show(ShowOptions::ForFloating(web_tab->GetHandle(),
                                             mojom::WebClientMode::kText));
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return sp_instance->IsDetached(); }, true));
  auto* sp_coordinator = GlicSidePanelCoordinator::GetForTab(web_tab);
  ASSERT_TRUE(sp_coordinator);
  EXPECT_EQ(sp_coordinator->state(), GlicSidePanelCoordinator::State::kShown);

  // Closing Floaty leaves `sp_instance`'s PanelStateKind as `kHidden` while
  // `web_tab`'s inactive Side Panel view stays in `kShown`; focusing the
  // browser window must keep `web_instance` active.
  coordinator().CloseFloatingPanel();
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return sp_instance->IsDetached(); }, false));
  ASSERT_OK(ActivateWindow(GetBrowser()));
  ASSERT_OK(RunUntilEqual<bool>([&]() { return session->IsActive(); }, true));
  ASSERT_OK(WaitForInstanceActive(web_instance));
  EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);

  // Reactivating the inactive Side Panel keeps `sp_coordinator->state()` at
  // `kShown`; `GlicWebHost` must observe global show/hide and yield immediately
  // so closing Side Panel later properly restores `web_instance`.
  sp_instance->Show(ShowOptions::ForSidePanel(*web_tab));
  ASSERT_OK(RunUntilEqual<bool>([&]() { return session->IsActive(); }, false));
  ASSERT_OK(WaitForInstanceActive(sp_instance));
  EXPECT_EQ(coordinator().GetActiveInstance(), sp_instance);

  ASSERT_OK(CloseGlicForTabAndWait(web_tab));
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return sp_instance->IsShowing(); }, false));
  ASSERT_OK(RunUntilEqual<bool>([&]() { return session->IsActive(); }, true));
  ASSERT_OK(WaitForInstanceActive(web_instance));
  EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);
}
#endif

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    RegisterWebHost_UnattachableHostDoesNotLeakOrMutateInstance) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*tab, GetUrl("a.com", "/title1.html"));
  const size_t initial_count = coordinator().GetInstances().size();

  GlicWebHost unattachable_host(
      /*tab=*/nullptr, *tab->GetContents()->GetPrimaryMainFrame());
  EXPECT_FALSE(unattachable_host.CanAttach());
  coordinator().RegisterWebHost(unattachable_host, std::nullopt, std::nullopt);
  EXPECT_FALSE(unattachable_host.IsAttached());
  EXPECT_EQ(coordinator().GetInstances().size(), initial_count);

  // Calling `RegisterWebTabConversation` with an unattachable `GlicWebHost`
  // must fail without mutating the source instance's conversation metadata.
  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          tab->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(session);
  GlicInstanceImpl* blank_instance = GetSessionInstanceImpl(session);
  ASSERT_TRUE(blank_instance);
  EXPECT_FALSE(blank_instance->RegisterWebTabConversation(
      unattachable_host, "conv-unattachable", "Should Not Apply", "t1"));
  EXPECT_FALSE(blank_instance->conversation_id().has_value());
}

IN_PROC_BROWSER_TEST_F(GlicWebHostBrowserTest,
                       TabCloseAndDiscard_DetachesWebHostImmediately) {
  tabs::TabInterface* keep_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*keep_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* close_tab =
      CreateAndActivateTab(GetUrl("b.com", "/title2.html"));
  ASSERT_TRUE(close_tab);

  GlicWebDocumentSession* close_session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          close_tab->GetContents()->GetPrimaryMainFrame(), "conv-close");
  ASSERT_TRUE(close_session);
  GlicInstanceImpl* close_instance = GetSessionInstanceImpl(close_session);
  ASSERT_TRUE(close_instance);
  // Pin `keep_tab` so `close_instance` stays alive across close for assertion.
  ASSERT_TRUE(close_session->sharing_manager()->PinTabs(
      {keep_tab->GetHandle()}, GlicPinTrigger::kTabPicker));

  // Register after `GlicWebHost` so this runs synchronously during
  // `OnTabWillDetach(kDelete)` before WebContents / DocumentUserData teardown.
  bool saw_will_detach_delete = false;
  bool detached_during_will_detach = false;
  base::CallbackListSubscription will_detach_sub =
      close_tab->RegisterWillDetach(base::BindLambdaForTesting(
          [&](tabs::TabInterface* /*tab*/,
              tabs::TabInterface::DetachReason reason) {
            if (reason == tabs::TabInterface::DetachReason::kDelete) {
              saw_will_detach_delete = true;
              detached_during_will_detach =
                  !close_instance->HasAttachedWebTabs() &&
                  !close_session->IsAttached();
            }
          }));

  GetTabListInterface()->CloseTab(close_tab->GetHandle());
  EXPECT_TRUE(saw_will_detach_delete);
  EXPECT_TRUE(detached_during_will_detach);
  EXPECT_FALSE(close_instance->HasAttachedWebTabs());

  // Discarding a background web tab must detach immediately and tear down its
  // blank instance.
  tabs::TabInterface* discard_tab =
      CreateBackgroundTab(GetUrl("c.com", "/title3.html"));
  ASSERT_TRUE(discard_tab);
  GetTabListInterface()->ActivateTab(keep_tab->GetHandle());

  GlicWebDocumentSession* discard_session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          discard_tab->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(discard_session);
  base::WeakPtr<GlicWebDocumentSession> weak_discard_session =
      discard_session->GetWeakPtr();
  GlicInstanceImpl* discard_blank = GetSessionInstanceImpl(discard_session);
  ASSERT_TRUE(discard_blank);
  base::WeakPtr<GlicInstanceImpl> weak_discard_blank =
      discard_blank->GetWeakPtr();
  ASSERT_TRUE(discard_session->sharing_manager()->PinTabs(
      {keep_tab->GetHandle()}, GlicPinTrigger::kTabPicker));

  bool saw_will_discard = false;
  bool detached_during_will_discard = false;
  base::CallbackListSubscription will_discard_sub =
      discard_tab->RegisterWillDiscardContents(base::BindLambdaForTesting(
          [&](tabs::TabInterface* /*tab*/,
              content::WebContents* /*old_contents*/,
              content::WebContents* /*new_contents*/) {
            saw_will_discard = true;
            detached_during_will_discard =
                (!weak_discard_blank ||
                 !weak_discard_blank->HasAttachedWebTabs()) &&
                (!weak_discard_session || !weak_discard_session->IsAttached());
          }));

  ASSERT_TRUE(GetTabListInterface()->DiscardTab(discard_tab->GetHandle()));
  if (saw_will_discard) {
    EXPECT_TRUE(detached_during_will_discard);
  }
  EXPECT_TRUE(!weak_discard_session || !weak_discard_session->IsAttached());
  if (weak_discard_blank) {
    EXPECT_FALSE(weak_discard_blank->HasAttachedWebTabs());
  }
  ASSERT_OK(WaitForInstanceDeletion(weak_discard_blank));
}

IN_PROC_BROWSER_TEST_F(
    GlicWebHostBrowserTest,
    InstanceDestroyedAfterReattach_DoesNotRestoreStaleConversationId) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  content::RenderFrameHost* rfh = web_tab->GetContents()->GetPrimaryMainFrame();

  // 1. Attach to "conv-a", detach (recording "conv-a" as detached), then
  // reattach to "conv-b" and archive "conv-b": `last_conversation_id_` must
  // stay "conv-b" rather than reverting to stale "conv-a".
  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(rfh, "conv-a");
  ASSERT_TRUE(session);
  session->Detach();

  ASSERT_EQ(GlicWebDocumentSession::EnsureForCurrentDocument(rfh, "conv-b"),
            session);
  ASSERT_TRUE(session->instance_id().has_value());
  coordinator().RemoveInstance(*session->instance_id(),
                               InstanceRemovalReason::kArchived);
  EXPECT_FALSE(session->IsAttached());

  ASSERT_EQ(GlicWebDocumentSession::EnsureForCurrentDocument(rfh), session);
  EXPECT_EQ(session->conversation_id(), "conv-b");

  // 2. Detach from "conv-b", reattach to a blank instance, and destroy that
  // blank instance: `last_conversation_id_` must stay nullopt rather than
  // reverting to stale "conv-b".
  session->Detach();
  ASSERT_EQ(GlicWebDocumentSession::EnsureForCurrentDocument(rfh, "conv-c"),
            session);
  ASSERT_TRUE(
      session->SwitchConversation(std::nullopt, std::nullopt, std::nullopt));
  ASSERT_FALSE(session->conversation_id().has_value());
  ASSERT_TRUE(session->instance_id().has_value());
  coordinator().RemoveInstance(*session->instance_id(),
                               InstanceRemovalReason::kArchived);
  EXPECT_FALSE(session->IsAttached());

  ASSERT_EQ(GlicWebDocumentSession::EnsureForCurrentDocument(rfh), session);
  EXPECT_FALSE(session->conversation_id().has_value());
}

#if !BUILDFLAG(IS_ANDROID)
class GlicWebHostFloatyPreemptionBrowserTest : public GlicWebHostBrowserTest {
 public:
  GlicWebHostFloatyPreemptionBrowserTest() {
    SetGlicPagePath("/glic/test_client/index.html");
  }
};

IN_PROC_BROWSER_TEST_F(GlicWebHostFloatyPreemptionBrowserTest,
                       WebTabActivation_StopsListeningFloaty) {
  tabs::TabInterface* web_tab = GetTabListInterface()->GetActiveTab();
  NavigateTab(*web_tab, GetUrl("a.com", "/title1.html"));
  tabs::TabInterface* other_tab =
      CreateBackgroundTab(GetUrl("b.com", "/title2.html"));
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));

  GlicWebDocumentSession* session =
      GlicWebDocumentSession::EnsureForCurrentDocument(
          web_tab->GetContents()->GetPrimaryMainFrame(), "conv-web-preempt");
  ASSERT_TRUE(session);
  GlicInstanceImpl* web_instance = GetSessionInstanceImpl(session);
  ASSERT_OK(WaitForInstanceActive(web_instance));

  // Switch away so `web_instance` becomes inactive, then open Floaty and put
  // its microphone in `kListening`.
  GetTabListInterface()->ActivateTab(other_tab->GetHandle());
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return web_instance->IsActive(); }, false));

  coordinator().Toggle(/*browser=*/nullptr, /*prevent_close=*/true,
                       mojom::InvocationSource::kTopChromeButton);
  GlicInstanceImpl* floaty_instance =
      static_cast<GlicInstanceImpl*>(coordinator().GetActiveInstance());
  ASSERT_TRUE(floaty_instance);
  ASSERT_TRUE(floaty_instance->IsDetached());
  ASSERT_OK(WaitForGlicClient(floaty_instance));

  content::RenderFrameHost* guest_frame =
      floaty_instance->host().GetGuestMainFrame();
  ASSERT_TRUE(guest_frame);
  ASSERT_EQ(true, content::EvalJs(guest_frame, R"js(
    (async () => {
      await window.client.getInitialized();
      window.__micStopped = false;
      window.client.stopMicrophone = async () => {
        window.__micStopped = true;
        window.client.browser.onMicrophoneStatusChange(0);
      };
      return true;
    })()
  )js"));

  floaty_instance->host().OnMicrophoneStatusChanged(
      mojom::MicrophoneStatus::kListening);
  ASSERT_EQ(floaty_instance->host().microphone_status(),
            mojom::MicrophoneStatus::kListening);

  // Activating the Gemini Web tab preempts the listening Floaty and requests
  // `StopMicrophone()` to preserve the single-active-instance invariant.
  GetTabListInterface()->ActivateTab(web_tab->GetHandle());
  ASSERT_OK(ActivateWindow(GetBrowser()));
  ASSERT_OK(RunUntilEqual<GlicInstance*>(
      [&]() { return coordinator().GetActiveInstance(); }, web_instance));
  ASSERT_OK(RunUntilEqual<mojom::MicrophoneStatus>(
      [&]() { return floaty_instance->host().microphone_status(); },
      mojom::MicrophoneStatus::kNotListening));
  EXPECT_EQ(coordinator().GetActiveInstance(), web_instance);
  EXPECT_EQ(true, content::EvalJs(guest_frame, "Boolean(window.__micStopped)"));
}
#endif

}  // namespace
}  // namespace glic
