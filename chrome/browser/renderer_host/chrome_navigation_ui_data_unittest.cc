// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/gtest_util.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/preloading/prefetch/no_state_prefetch/no_state_prefetch_manager_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/task_id.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_handle.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_manager.h"
#include "components/offline_pages/buildflags/buildflags.h"
#include "components/offline_pages/core/request_header/offline_page_navigation_ui_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/prerender/prerender.mojom.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/browser/extension_navigation_ui_data.h"
#endif

namespace {

using ChromeNavigationUIDataTest = ChromeRenderViewHostTestHarness;

// Verifies `ChromeNavigationUIData` starts unbound and binds at navigation
// start.
TEST_F(ChromeNavigationUIDataTest, UnboundUntilPopulateFromNavigationHandle) {
  constexpr int64_t kBookmarkId = 42;
  auto upfront_ui_data = std::make_unique<ChromeNavigationUIData>(
      /*navigation_initiator=*/std::nullopt);
  upfront_ui_data->set_bookmark_id(kBookmarkId);
  upfront_ui_data->set_is_using_https_as_default_scheme(true);
  upfront_ui_data->set_force_no_https_upgrade(true);
  upfront_ui_data->set_navigation_initiated_from_sync(true);

  EXPECT_FALSE(upfront_ui_data->is_bound_for_testing());
  EXPECT_FALSE(upfront_ui_data->is_no_state_prefetching());
  EXPECT_EQ(actor::TaskId(), upfront_ui_data->actor_task_id());
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  EXPECT_EQ(nullptr, upfront_ui_data->GetExtensionNavigationUIData());
#endif

  const GURL kUrl("https://example.com/");
  content::NavigationController::LoadURLParams load_url_params(kUrl);
  load_url_params.navigation_ui_data = std::move(upfront_ui_data);

  web_contents()->GetController().LoadURLWithParams(load_url_params);
  auto navigation = content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController());

  content::NavigationHandle* handle = navigation->GetNavigationHandle();
  ASSERT_NE(nullptr, handle);
  const auto* bound_ui_data =
      static_cast<const ChromeNavigationUIData*>(handle->GetNavigationUIData());
  ASSERT_NE(nullptr, bound_ui_data);
  EXPECT_TRUE(bound_ui_data->is_bound_for_testing());
  EXPECT_EQ(kBookmarkId, bound_ui_data->bookmark_id());
  EXPECT_TRUE(bound_ui_data->is_using_https_as_default_scheme());
  EXPECT_TRUE(bound_ui_data->force_no_https_upgrade());
  EXPECT_TRUE(bound_ui_data->navigation_initiated_from_sync());
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  ASSERT_NE(nullptr, bound_ui_data->GetExtensionNavigationUIData());
  EXPECT_EQ(
      main_rfh()->GetFrameTreeNodeId(),
      bound_ui_data->GetExtensionNavigationUIData()->frame_tree_node_id());
#endif
}

// Verifies `Clone()` copies all fields while
// `MaybeCreateForRedispatchedNavigation()` carries over only
// `RedispatchCarriedData` (or returns `nullptr` when all carried fields are at
// their defaults) and strips `EnvironmentData` and `offline_page_data_`.
TEST_F(ChromeNavigationUIDataTest,
       CloneVsMaybeCreateForRedispatchedNavigation) {
  constexpr int64_t kBookmarkId = 99;
#if BUILDFLAG(IS_ANDROID)
  constexpr int64_t kTwaLaunchToken = 555;
#endif

  // No carried field set: re-dispatch yields `nullptr` even if other
  // caller-set fields are set.
  ChromeNavigationUIData no_carried_fields(
      /*navigation_initiator=*/std::nullopt);
  no_carried_fields.set_bookmark_id(kBookmarkId);
  no_carried_fields.set_is_using_https_as_default_scheme(true);
  no_carried_fields.set_force_no_https_upgrade(true);
  EXPECT_EQ(nullptr, no_carried_fields.MaybeCreateForRedispatchedNavigation());

  // Only the initiator set: re-dispatch carries it over.
  ChromeNavigationUIData initiator_only(
      chrome_navigation_initiator::kOmniboxDirectUrlInput);
  std::unique_ptr<content::NavigationUIData> initiator_only_redispatch =
      initiator_only.MaybeCreateForRedispatchedNavigation();
  ASSERT_NE(nullptr, initiator_only_redispatch);
  const auto* initiator_only_chrome =
      static_cast<const ChromeNavigationUIData*>(
          initiator_only_redispatch.get());
  EXPECT_FALSE(initiator_only_chrome->navigation_initiated_from_sync());
  EXPECT_EQ(chrome_navigation_initiator::kOmniboxDirectUrlInput,
            initiator_only_chrome->navigation_initiator());

  actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return std::make_unique<actor::ActorKeyedServiceFake>(
            Profile::FromBrowserContext(context));
      }));
  actor::TestTabState tab_state(web_contents());
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       &tab_state.tab);
  base::ScopedClosureRunner remove_tab_lookup(base::BindOnce(
      [](content::WebContents* contents) {
        contents->RemoveUserData(tabs::TabLookupFromWebContents::UserDataKey());
      },
      web_contents()));
  auto* actor_service = static_cast<actor::ActorKeyedServiceFake*>(
      actor::ActorKeyedService::Get(profile()));
  actor::TaskId expected_task_id = actor_service->CreateTaskForTesting();
  ASSERT_NE(actor::TaskId(), expected_task_id);
  actor::AddTabToTask(tab_state.tab, *actor_service->GetTask(expected_task_id));

  auto upfront_ui_data = std::make_unique<ChromeNavigationUIData>(
      chrome_navigation_initiator::kOmniboxDirectUrlInput);
  upfront_ui_data->set_bookmark_id(kBookmarkId);
  upfront_ui_data->set_is_using_https_as_default_scheme(true);
  upfront_ui_data->set_force_no_https_upgrade(true);
  upfront_ui_data->set_navigation_initiated_from_sync(true);
#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
  upfront_ui_data->SetOfflinePageNavigationUIData(
      offline_pages::OfflinePageNavigationUIData(/*is_offline_page=*/true));
#endif
#if BUILDFLAG(IS_ANDROID)
  upfront_ui_data->set_twa_launch_token(kTwaLaunchToken);
#endif

  const GURL kUrl1("https://example.com/first");
  content::NavigationController::LoadURLParams load_params_1(kUrl1);
  load_params_1.navigation_ui_data = std::move(upfront_ui_data);

  web_contents()->GetController().LoadURLWithParams(load_params_1);
  auto nav1 = content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController());

  content::NavigationHandle* handle1 = nav1->GetNavigationHandle();
  ASSERT_NE(nullptr, handle1);
  auto* nav1_ui_data =
      static_cast<ChromeNavigationUIData*>(handle1->GetNavigationUIData());
  ASSERT_NE(nullptr, nav1_ui_data);
  ASSERT_TRUE(nav1_ui_data->is_bound_for_testing());
  EXPECT_EQ(expected_task_id, nav1_ui_data->actor_task_id());

  // Same-navigation copy: copies all fields, including `EnvironmentData`.
  std::unique_ptr<content::NavigationUIData> intra_nav_clone =
      nav1_ui_data->Clone();
  const auto* cloned_bound =
      static_cast<const ChromeNavigationUIData*>(intra_nav_clone.get());
  EXPECT_TRUE(cloned_bound->is_bound_for_testing());
  EXPECT_EQ(kBookmarkId, cloned_bound->bookmark_id());
  EXPECT_TRUE(cloned_bound->is_using_https_as_default_scheme());
  EXPECT_TRUE(cloned_bound->force_no_https_upgrade());
  EXPECT_TRUE(cloned_bound->navigation_initiated_from_sync());
  EXPECT_EQ(chrome_navigation_initiator::kOmniboxDirectUrlInput,
            cloned_bound->navigation_initiator());
  EXPECT_EQ(expected_task_id, cloned_bound->actor_task_id());
#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
  ASSERT_NE(nullptr, cloned_bound->GetOfflinePageNavigationUIData());
  EXPECT_NE(nav1_ui_data->GetOfflinePageNavigationUIData(),
            cloned_bound->GetOfflinePageNavigationUIData());
  EXPECT_TRUE(
      cloned_bound->GetOfflinePageNavigationUIData()->is_offline_page());
#endif
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(kTwaLaunchToken, cloned_bound->twa_launch_token());
#endif
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  ASSERT_NE(nullptr, cloned_bound->GetExtensionNavigationUIData());
  EXPECT_EQ(main_rfh()->GetFrameTreeNodeId(),
            cloned_bound->GetExtensionNavigationUIData()->frame_tree_node_id());
#endif

  // Re-dispatch: keeps only `RedispatchCarriedData` and drops the rest.
  std::unique_ptr<content::NavigationUIData> redispatched =
      nav1_ui_data->MaybeCreateForRedispatchedNavigation();
  ASSERT_NE(nullptr, redispatched);
  const auto* redispatched_unbound =
      static_cast<const ChromeNavigationUIData*>(redispatched.get());
  EXPECT_FALSE(redispatched_unbound->is_bound_for_testing());
  EXPECT_EQ(std::nullopt, redispatched_unbound->bookmark_id());
  EXPECT_FALSE(redispatched_unbound->is_using_https_as_default_scheme());
  EXPECT_FALSE(redispatched_unbound->force_no_https_upgrade());
  EXPECT_TRUE(redispatched_unbound->navigation_initiated_from_sync());
  EXPECT_EQ(chrome_navigation_initiator::kOmniboxDirectUrlInput,
            redispatched_unbound->navigation_initiator());
  EXPECT_EQ(actor::TaskId(), redispatched_unbound->actor_task_id());
#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
  ASSERT_NE(nullptr, redispatched_unbound->GetOfflinePageNavigationUIData());
  EXPECT_NE(nav1_ui_data->GetOfflinePageNavigationUIData(),
            redispatched_unbound->GetOfflinePageNavigationUIData());
  EXPECT_FALSE(redispatched_unbound->GetOfflinePageNavigationUIData()
                   ->is_offline_page());
#endif
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(std::nullopt, redispatched_unbound->twa_launch_token());
#endif
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  EXPECT_EQ(nullptr, redispatched_unbound->GetExtensionNavigationUIData());
#endif

  // Binding the re-dispatched instance to a new navigation snapshots fresh
  // `EnvironmentData` while preserving carried fields.
  std::unique_ptr<content::WebContents> second_web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  ASSERT_NE(main_rfh()->GetFrameTreeNodeId(),
            second_web_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId());

  const GURL kUrl2("http://example.com/fallback");
  content::NavigationController::LoadURLParams load_params_2(kUrl2);
  load_params_2.navigation_ui_data = std::move(redispatched);

  second_web_contents->GetController().LoadURLWithParams(load_params_2);
  auto nav2 = content::NavigationSimulator::CreateFromPending(
      second_web_contents->GetController());

  content::NavigationHandle* handle2 = nav2->GetNavigationHandle();
  ASSERT_NE(nullptr, handle2);
  const auto* nav2_ui_data = static_cast<const ChromeNavigationUIData*>(
      handle2->GetNavigationUIData());
  ASSERT_NE(nullptr, nav2_ui_data);
  EXPECT_TRUE(nav2_ui_data->is_bound_for_testing());
  EXPECT_EQ(std::nullopt, nav2_ui_data->bookmark_id());
  EXPECT_FALSE(nav2_ui_data->is_using_https_as_default_scheme());
  EXPECT_TRUE(nav2_ui_data->navigation_initiated_from_sync());
  EXPECT_EQ(chrome_navigation_initiator::kOmniboxDirectUrlInput,
            nav2_ui_data->navigation_initiator());
  EXPECT_EQ(actor::TaskId(), nav2_ui_data->actor_task_id());
#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
  ASSERT_NE(nullptr, nav2_ui_data->GetOfflinePageNavigationUIData());
  EXPECT_FALSE(
      nav2_ui_data->GetOfflinePageNavigationUIData()->is_offline_page());
#endif
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(std::nullopt, nav2_ui_data->twa_launch_token());
#endif
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  ASSERT_NE(nullptr, nav2_ui_data->GetExtensionNavigationUIData());
  EXPECT_EQ(second_web_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId(),
            nav2_ui_data->GetExtensionNavigationUIData()->frame_tree_node_id());
#endif

  // Calling `PopulateFromNavigationHandle()` on an already-bound instance
  // overwrites its `EnvironmentData` and re-evaluates scheme-dependent state.
  intra_nav_clone->PopulateFromNavigationHandle(*handle2);
  EXPECT_TRUE(cloned_bound->is_bound_for_testing());
  EXPECT_EQ(kBookmarkId, cloned_bound->bookmark_id());
  EXPECT_FALSE(cloned_bound->is_using_https_as_default_scheme());
  EXPECT_EQ(actor::TaskId(), cloned_bound->actor_task_id());
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  ASSERT_NE(nullptr, cloned_bound->GetExtensionNavigationUIData());
  EXPECT_EQ(second_web_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId(),
            cloned_bound->GetExtensionNavigationUIData()->frame_tree_node_id());
#endif
}

// Verifies `ChromeNavigationUIData::CloneUnboundOrNew()` handles null and
// unbound inputs and `CHECK`-fails if passed an already-bound or loader-mutated
// instance.
TEST_F(ChromeNavigationUIDataTest, CloneUnboundOrNew) {
  constexpr int64_t kBookmarkId = 77;
  std::unique_ptr<ChromeNavigationUIData> from_null =
      ChromeNavigationUIData::CloneUnboundOrNew(nullptr);
  ASSERT_NE(nullptr, from_null);
  EXPECT_FALSE(from_null->is_bound_for_testing());
  EXPECT_EQ(std::nullopt, from_null->bookmark_id());
  EXPECT_EQ(std::nullopt, from_null->navigation_initiator());

  auto source = std::make_unique<ChromeNavigationUIData>(
      chrome_navigation_initiator::kBookmarkBar);
  source->set_bookmark_id(kBookmarkId);
  source->set_is_using_https_as_default_scheme(true);
  source->set_force_no_https_upgrade(true);
  source->set_navigation_initiated_from_sync(true);

  std::unique_ptr<ChromeNavigationUIData> cloned_unbound =
      ChromeNavigationUIData::CloneUnboundOrNew(source.get());
  ASSERT_NE(nullptr, cloned_unbound);
  EXPECT_NE(source.get(), cloned_unbound.get());
  EXPECT_FALSE(cloned_unbound->is_bound_for_testing());
  EXPECT_EQ(kBookmarkId, cloned_unbound->bookmark_id());
  EXPECT_TRUE(cloned_unbound->is_using_https_as_default_scheme());
  EXPECT_TRUE(cloned_unbound->force_no_https_upgrade());
  EXPECT_TRUE(cloned_unbound->navigation_initiated_from_sync());
  EXPECT_EQ(chrome_navigation_initiator::kBookmarkBar,
            cloned_unbound->navigation_initiator());

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  navigation->Start();
  content::NavigationHandle* handle = navigation->GetNavigationHandle();
  ASSERT_NE(nullptr, handle);
  ChromeNavigationUIData bound_source(handle);
  ASSERT_TRUE(bound_source.is_bound_for_testing());
  EXPECT_CHECK_DEATH(ChromeNavigationUIData::CloneUnboundOrNew(&bound_source));

#if BUILDFLAG(ENABLE_OFFLINE_PAGES)
  ChromeNavigationUIData offline_source(/*navigation_initiator=*/std::nullopt);
  offline_source.SetOfflinePageNavigationUIData(
      offline_pages::OfflinePageNavigationUIData(/*is_offline_page=*/true));
  EXPECT_CHECK_DEATH(
      ChromeNavigationUIData::CloneUnboundOrNew(&offline_source));
#endif
}

// Verifies the `ChromeNavigationUIData(content::NavigationHandle*)`
// constructor and `is_no_state_prefetching()` across `Clone()` and
// `MaybeCreateForRedispatchedNavigation()`.
TEST_F(ChromeNavigationUIDataTest,
       HandleConstructorAndNoStatePrefetchEnvironmentData) {
  constexpr int64_t kBookmarkId = 123;
  const GURL kPrefetchUrl("https://example.com/prefetch");
  prerender::NoStatePrefetchManager* no_state_prefetch_manager =
      prerender::NoStatePrefetchManagerFactory::GetForBrowserContext(profile());
  ASSERT_NE(nullptr, no_state_prefetch_manager);

  std::unique_ptr<prerender::NoStatePrefetchHandle> prefetch_handle =
      no_state_prefetch_manager->StartPrefetchingFromLinkRelPrerender(
          /*process_id=*/-1, /*route_id=*/-1, kPrefetchUrl,
          blink::mojom::PrerenderTriggerType::kLinkRelPrerender,
          content::Referrer(), url::Origin::Create(kPrefetchUrl),
          /*initiator_navigation_state=*/nullptr, gfx::Size(640, 480));
  const std::vector<content::WebContents*> prefetch_contents =
      no_state_prefetch_manager->GetAllNoStatePrefetchingContentsForTesting();
  ASSERT_EQ(1u, prefetch_contents.size());
  content::WebContents* prefetch_web_contents = prefetch_contents[0];
  ASSERT_NE(nullptr, prefetch_web_contents);

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      kPrefetchUrl, prefetch_web_contents);
  navigation->Start();
  content::NavigationHandle* handle = navigation->GetNavigationHandle();
  ASSERT_NE(nullptr, handle);

  ChromeNavigationUIData handle_constructed(handle);
  handle_constructed.set_bookmark_id(kBookmarkId);
  EXPECT_EQ(nullptr, handle_constructed.MaybeCreateForRedispatchedNavigation());
  handle_constructed.set_navigation_initiated_from_sync(true);
  EXPECT_TRUE(handle_constructed.is_bound_for_testing());
  EXPECT_TRUE(handle_constructed.is_no_state_prefetching());
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  ASSERT_NE(nullptr, handle_constructed.GetExtensionNavigationUIData());
  EXPECT_EQ(
      prefetch_web_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId(),
      handle_constructed.GetExtensionNavigationUIData()->frame_tree_node_id());
#endif

  std::unique_ptr<content::NavigationUIData> cloned =
      handle_constructed.Clone();
  const auto* cloned_chrome =
      static_cast<const ChromeNavigationUIData*>(cloned.get());
  EXPECT_TRUE(cloned_chrome->is_bound_for_testing());
  EXPECT_EQ(kBookmarkId, cloned_chrome->bookmark_id());
  EXPECT_TRUE(cloned_chrome->navigation_initiated_from_sync());
  EXPECT_TRUE(cloned_chrome->is_no_state_prefetching());

  std::unique_ptr<content::NavigationUIData> cloned_for_new_nav =
      handle_constructed.MaybeCreateForRedispatchedNavigation();
  ASSERT_NE(nullptr, cloned_for_new_nav);
  const auto* cloned_unbound =
      static_cast<const ChromeNavigationUIData*>(cloned_for_new_nav.get());
  EXPECT_FALSE(cloned_unbound->is_bound_for_testing());
  EXPECT_EQ(std::nullopt, cloned_unbound->bookmark_id());
  EXPECT_TRUE(cloned_unbound->navigation_initiated_from_sync());
  EXPECT_FALSE(cloned_unbound->is_no_state_prefetching());

  no_state_prefetch_manager->CancelAllPrerenders();
}

}  // namespace
