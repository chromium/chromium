// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/navigator/browser_navigator_params_utils.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "build/build_config.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/memory/raw_ptr.h"
#include "chrome/android/chrome_jni_headers/TabAndroidTestHelper_jni.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "content/public/browser/navigation_entry.h"
#include "third_party/jni_zero/jni_zero.h"
#endif

using ::testing::_;
using ::testing::Return;
using ::testing::ReturnRef;

class BrowserNavigatorParamsUtilsTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

#if BUILDFLAG(IS_ANDROID)
    // On Android, initialize the Java and native Tab objects.
    JNIEnv* env = jni_zero::AttachCurrentThread();
    // `TabImpl` implements `Tab`; JNI mirror types have a flat hierarchy.
    java_tab_ = TabAndroidTestHelperJni::createAndInitializeTabImpl(
                    env, /*tabId=*/1, profile()->GetJavaObject(),
                    static_cast<int32_t>(TabModel::TabLaunchType::FROM_LINK))
                    .As<JTab>();
    EXPECT_FALSE(java_tab_.is_null()) << "Java tab creation failed.";

    tab_android_ = TabAndroid::GetNativeTab(env, java_tab_);
    EXPECT_NE(tab_android_, nullptr)
        << "Failed to get native TabAndroid from Java TabImpl";
#endif

    mock_browser_ =
        std::make_unique<testing::NiceMock<MockBrowserWindowInterface>>();
    mock_tab_list_ =
        std::make_unique<testing::NiceMock<MockTabListInterface>>();

    EXPECT_CALL(*mock_browser_, GetProfile()).WillRepeatedly(Return(profile()));
    const MockBrowserWindowInterface* const_mock_browser = mock_browser_.get();
    EXPECT_CALL(*const_mock_browser, GetUnownedUserDataHost())
        .WillRepeatedly(ReturnRef(unowned_user_data_host_));

    tab_list_registration_ =
        std::make_unique<ui::ScopedUnownedUserData<TabListInterface>>(
            mock_browser_->GetUnownedUserDataHost(), *mock_tab_list_);

    // Setup 3 dummy tabs.
    for (int i = 0; i < 3; ++i) {
      auto web_contents =
          content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
      auto mock_tab = std::make_unique<tabs::MockTabInterface>();
      EXPECT_CALL(*mock_tab, GetContents())
          .WillRepeatedly(Return(web_contents.get()));
      web_contents_list_.push_back(std::move(web_contents));
      mock_tabs_.push_back(std::move(mock_tab));
    }

    content::WebContentsTester::For(web_contents_list_[0].get())
        ->NavigateAndCommit(GURL(kUrl1));
    content::WebContentsTester::For(web_contents_list_[1].get())
        ->NavigateAndCommit(GURL(kUrl2));
    content::WebContentsTester::For(web_contents_list_[2].get())
        ->NavigateAndCommit(GURL(kUrl3));

    EXPECT_CALL(*mock_tab_list_, GetTabCount())
        .WillRepeatedly(Return(mock_tabs_.size()));
    EXPECT_CALL(*mock_tab_list_, GetActiveIndex()).WillRepeatedly(Return(0));

    ON_CALL(*mock_tab_list_, GetTab(_))
        .WillByDefault([this](int index) -> tabs::TabInterface* {
          if (index >= 0 && index < static_cast<int>(mock_tabs_.size())) {
            return mock_tabs_[index].get();
          }
          return nullptr;
        });
  }

  void TearDown() override {
    tab_list_registration_.reset();
    mock_tab_list_.reset();
    mock_browser_.reset();
    mock_tabs_.clear();
    web_contents_list_.clear();

#if BUILDFLAG(IS_ANDROID)
    DeleteContents();
    tab_android_ = nullptr;
    if (!java_tab_.is_null()) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      // Call the destroy() method on the Java TabImpl object.
      // This will trigger TabAndroid::Destroy() via JNI.
      auto tab_impl_class =
          jni_zero::AdoptRef(env, env->GetObjectClass(java_tab_.obj()));
      EXPECT_FALSE(tab_impl_class.is_null());

      jmethodID destroy_method =
          env->GetMethodID(tab_impl_class.obj(), "destroy", "()I");
      EXPECT_NE(nullptr, destroy_method)
          << "Failed to find TabImpl.destroy() method";
      env->CallIntMethod(java_tab_.obj(), destroy_method);
    }
    java_tab_.Reset();
#endif

    ChromeRenderViewHostTestHarness::TearDown();
  }

  NavigateParams NavigateParamsForTest(
      GURL url,
      ui::mojom::WindowOpenDisposition disposition =
          ui::mojom::WindowOpenDisposition::kSingletonTab) {
    NavigateParams params(profile(), url,
                          ui::PageTransition::PAGE_TRANSITION_TYPED);
    params.disposition = disposition;
    return params;
  }

  MockBrowserWindowInterface* browser() { return mock_browser_.get(); }

#if BUILDFLAG(IS_ANDROID)
  TabAndroid* tab_android() const { return tab_android_; }
#endif

  const char* kUrl1 = "http://1.chromium.org/1";
  const char* kUrl2 = "http://2.chromium.org/2";
  const char* kUrl3 = "https://3.chromium.org/3";

 private:
  std::unique_ptr<testing::NiceMock<MockBrowserWindowInterface>> mock_browser_;
  std::unique_ptr<testing::NiceMock<MockTabListInterface>> mock_tab_list_;
  std::unique_ptr<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  ui::UnownedUserDataHost unowned_user_data_host_;

  std::vector<std::unique_ptr<content::WebContents>> web_contents_list_;
  std::vector<std::unique_ptr<tabs::MockTabInterface>> mock_tabs_;

#if BUILDFLAG(IS_ANDROID)
  jni_zero::ScopedJavaGlobalRef<JTab> java_tab_;
  raw_ptr<TabAndroid> tab_android_ = nullptr;
#endif
};

TEST_F(BrowserNavigatorParamsUtilsTest, FindsExactMatch) {
  EXPECT_EQ(GetIndexOfExistingTabMatchingURL(
                browser(), NavigateParamsForTest(GURL(kUrl1))),
            0);
  EXPECT_EQ(GetIndexOfExistingTabMatchingURL(
                browser(), NavigateParamsForTest(GURL(kUrl2))),
            1);
}

TEST_F(BrowserNavigatorParamsUtilsTest, FindsWithDifferentRef) {
  auto params = NavigateParamsForTest(GURL(kUrl1).Resolve("/1#ref"));
  EXPECT_EQ(GetIndexOfExistingTabMatchingURL(browser(), params), 0);
}

TEST_F(BrowserNavigatorParamsUtilsTest, DoesNotFindNonSingletonDisposition) {
  auto params = NavigateParamsForTest(
      GURL(kUrl1), ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_EQ(GetIndexOfExistingTabMatchingURL(browser(), params), -1);
}

TEST_F(BrowserNavigatorParamsUtilsTest, DoesNotFindViewSource) {
  auto params =
      NavigateParamsForTest(GURL("view-source:http://1.chromium.org/1"));
  EXPECT_EQ(GetIndexOfExistingTabMatchingURL(browser(), params), -1);
}

TEST_F(BrowserNavigatorParamsUtilsTest, DoesNotFindDifferentPath) {
  auto params = NavigateParamsForTest(GURL(kUrl1).Resolve("/a"));
  EXPECT_EQ(GetIndexOfExistingTabMatchingURL(browser(), params), -1);
}

TEST_F(BrowserNavigatorParamsUtilsTest,
       DoesNotOverrideUserAgentForNullContents) {
  auto params = NavigateParamsForTest(GURL(kUrl1));
  EXPECT_EQ(
      LoadURLParamsFromNavigateParams(nullptr, &params).override_user_agent,
      content::NavigationController::UA_OVERRIDE_INHERIT);
}

TEST_F(BrowserNavigatorParamsUtilsTest,
       DoesNotOverrideUserAgentWithoutTabAndroid) {
  auto params = NavigateParamsForTest(GURL(kUrl1));
  EXPECT_EQ(LoadURLParamsFromNavigateParams(web_contents(), &params)
                .override_user_agent,
            content::NavigationController::UA_OVERRIDE_INHERIT);
}

// Verifies upfront `ChromeNavigationUIData` is preserved across
// `OpenURLParams`, `NavigateParams`, and repeated `LoadURLParams` conversions.
//
// Scenario:
//
// - Build `OpenURLParams` with upfront caller-supplied `ChromeNavigationUIData`
//   fields and populate `NavigateParams` via
//   `FillNavigateParamsFromOpenURLParams()`.
// - Call `LoadURLParamsFromNavigateParams()` twice on the same `NavigateParams`
//   and verify both returned `LoadURLParams` carry unbound
//   `ChromeNavigationUIData` clones with all caller-supplied fields intact.
TEST_F(BrowserNavigatorParamsUtilsTest,
       ForwardsUpfrontNavigationUIDataAcrossOpenURLAndNavigateParams) {
  constexpr int64_t kBookmarkId = 123;

  content::OpenURLParams open_url_params(
      GURL(kUrl3), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_TYPED,
      /*is_renderer_initiated=*/false);
  auto upfront_ui_data = std::make_unique<ChromeNavigationUIData>(
      /*navigation_initiator=*/std::nullopt);
  upfront_ui_data->set_bookmark_id(kBookmarkId);
  upfront_ui_data->set_is_using_https_as_default_scheme(true);
  upfront_ui_data->set_force_no_https_upgrade(true);
#if !BUILDFLAG(IS_ANDROID)
  upfront_ui_data->set_navigation_initiated_from_sync(true);
#endif
  open_url_params.navigation_ui_data = std::move(upfront_ui_data);

  NavigateParams nav_params = NavigateParamsForTest(GURL(kUrl3));
  nav_params.FillNavigateParamsFromOpenURLParams(open_url_params);
  ASSERT_NE(nullptr, nav_params.navigation_ui_data);
  EXPECT_FALSE(nav_params.navigation_ui_data->is_bound_for_testing());
  EXPECT_FALSE(nav_params.is_using_https_as_default_scheme);
  EXPECT_FALSE(nav_params.url_typed_with_http_scheme);

  auto load_params_1 =
      LoadURLParamsFromNavigateParams(web_contents(), &nav_params);
  auto load_params_2 =
      LoadURLParamsFromNavigateParams(web_contents(), &nav_params);
  ASSERT_NE(nullptr, load_params_1.navigation_ui_data);
  ASSERT_NE(nullptr, load_params_2.navigation_ui_data);
  EXPECT_NE(load_params_1.navigation_ui_data.get(),
            load_params_2.navigation_ui_data.get());

  const auto* ui_data_1 = static_cast<const ChromeNavigationUIData*>(
      load_params_1.navigation_ui_data.get());
  EXPECT_FALSE(ui_data_1->is_bound_for_testing());
  EXPECT_EQ(kBookmarkId, ui_data_1->bookmark_id());
  EXPECT_TRUE(ui_data_1->is_using_https_as_default_scheme());
  EXPECT_TRUE(ui_data_1->force_no_https_upgrade());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(ui_data_1->navigation_initiated_from_sync());
#endif

  const auto* ui_data_2 = static_cast<const ChromeNavigationUIData*>(
      load_params_2.navigation_ui_data.get());
  EXPECT_FALSE(ui_data_2->is_bound_for_testing());
  EXPECT_EQ(kBookmarkId, ui_data_2->bookmark_id());
  EXPECT_TRUE(ui_data_2->is_using_https_as_default_scheme());
  EXPECT_TRUE(ui_data_2->force_no_https_upgrade());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(ui_data_2->navigation_initiated_from_sync());
#endif
}

// Verifies `NavigateParams` boolean flags overlay onto an existing
// `NavigateParams::navigation_ui_data` without clobbering caller-supplied
// fields.
TEST_F(BrowserNavigatorParamsUtilsTest,
       OverlaysNavigateParamsFlagsOntoExistingNavigationUIData) {
  constexpr int64_t kOverlayBookmarkId = 456;

  NavigateParams overlay_params = NavigateParamsForTest(GURL(kUrl3));
  auto bookmark_only = std::make_unique<ChromeNavigationUIData>(
      /*navigation_initiator=*/std::nullopt);
  bookmark_only->set_bookmark_id(kOverlayBookmarkId);
  overlay_params.navigation_ui_data = std::move(bookmark_only);
  overlay_params.is_using_https_as_default_scheme = true;
  overlay_params.url_typed_with_http_scheme = true;
#if !BUILDFLAG(IS_ANDROID)
  overlay_params.navigation_initiated_from_sync = true;
#endif

  auto overlay_load_params =
      LoadURLParamsFromNavigateParams(web_contents(), &overlay_params);
  ASSERT_NE(nullptr, overlay_load_params.navigation_ui_data);
  const auto* overlay_ui_data = static_cast<const ChromeNavigationUIData*>(
      overlay_load_params.navigation_ui_data.get());
  EXPECT_EQ(kOverlayBookmarkId, overlay_ui_data->bookmark_id());
  EXPECT_TRUE(overlay_ui_data->is_using_https_as_default_scheme());
  EXPECT_TRUE(overlay_ui_data->force_no_https_upgrade());
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(overlay_ui_data->navigation_initiated_from_sync());
#endif
}

// Verifies re-issued main-frame navigations carrying an explicit primary main
// frame `FrameTreeNodeId` and `MaybeCreateForRedispatchedNavigation()` output
// (as produced by `OpenURLParams::FromNavigationHandle()`) forward carried
// fields through `FillNavigateParamsFromOpenURLParams()` and
// `LoadURLParamsFromNavigateParams()`.
TEST_F(BrowserNavigatorParamsUtilsTest,
       ForwardsClonedNavigationUIDataOnPrimaryMainFrameFallback) {
  constexpr int64_t kBookmarkId = 123;

  auto original_ui_data = std::make_unique<ChromeNavigationUIData>(
      /*navigation_initiator=*/std::nullopt);
  original_ui_data->set_bookmark_id(kBookmarkId);
  original_ui_data->set_is_using_https_as_default_scheme(true);
  original_ui_data->set_navigation_initiated_from_sync(true);

  content::OpenURLParams fallback_open_url_params(
      GURL(kUrl3), content::Referrer(),
      web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_TYPED,
      /*is_renderer_initiated=*/false);
  fallback_open_url_params.navigation_ui_data =
      original_ui_data->MaybeCreateForRedispatchedNavigation();
  ASSERT_NE(nullptr, fallback_open_url_params.navigation_ui_data);

  NavigateParams fallback_params = NavigateParamsForTest(GURL(kUrl3));
  fallback_params.FillNavigateParamsFromOpenURLParams(fallback_open_url_params);
  ASSERT_FALSE(fallback_params.frame_tree_node_id.is_null());

  auto fallback_load_params =
      LoadURLParamsFromNavigateParams(web_contents(), &fallback_params);
  ASSERT_NE(nullptr, fallback_load_params.navigation_ui_data);
  const auto* fallback_ui_data = static_cast<const ChromeNavigationUIData*>(
      fallback_load_params.navigation_ui_data.get());
  EXPECT_FALSE(fallback_ui_data->is_bound_for_testing());
  EXPECT_EQ(std::nullopt, fallback_ui_data->bookmark_id());
  EXPECT_FALSE(fallback_ui_data->is_using_https_as_default_scheme());
  EXPECT_FALSE(fallback_ui_data->force_no_https_upgrade());
  EXPECT_TRUE(fallback_ui_data->navigation_initiated_from_sync());
}

// Verifies `LoadURLParamsFromNavigateParams()` does not populate
// `navigation_ui_data` for subframe navigations.
TEST_F(BrowserNavigatorParamsUtilsTest,
       DoesNotPopulateNavigationUIDataForSubframeNavigations) {
  auto main_params = NavigateParamsForTest(GURL(kUrl1));
  auto main_load_url_params =
      LoadURLParamsFromNavigateParams(web_contents(), &main_params);
  web_contents()->GetController().LoadURLWithParams(main_load_url_params);
  content::WebContentsTester::For(web_contents())->CommitPendingNavigation();

  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  ASSERT_NE(nullptr, subframe);

  auto subframe_params = NavigateParamsForTest(GURL(kUrl3));
  subframe_params.frame_tree_node_id = subframe->GetFrameTreeNodeId();
  subframe_params.is_using_https_as_default_scheme = true;

  auto subframe_load_url_params =
      LoadURLParamsFromNavigateParams(web_contents(), &subframe_params);
  EXPECT_EQ(nullptr, subframe_load_url_params.navigation_ui_data);
}

TEST_F(BrowserNavigatorParamsUtilsTest,
       RemoveExtraHeadersOnCrossOriginRedirectDefaultsToFalseAndCopies) {
  auto params = NavigateParamsForTest(GURL(kUrl1));
  params.extra_headers = "Content-Type: application/x-www-form-urlencoded\r\n";
  EXPECT_FALSE(params.remove_extra_headers_on_cross_origin_redirect);
  EXPECT_FALSE(LoadURLParamsFromNavigateParams(&params)
                   .remove_extra_headers_on_cross_origin_redirect);

  params.remove_extra_headers_on_cross_origin_redirect = true;
  EXPECT_TRUE(LoadURLParamsFromNavigateParams(&params)
                  .remove_extra_headers_on_cross_origin_redirect);
}

// Verifies `NavigateParams::TargetsPrimaryMainFrameOf()` and
// `LoadURLParamsFromNavigateParams()` across `frame_tree_node_id` and
// `frame_name` combinations, matching
// `NavigationControllerImpl::GetTargetFrameTreeNodeForNavigation()`.
TEST_F(BrowserNavigatorParamsUtilsTest, TargetsPrimaryMainFrameOf) {
  content::WebContents::CreateParams create_params(profile());
  create_params.main_frame_name = "main_frame";
  std::unique_ptr<content::WebContents> named_contents(
      content::WebContentsTester::CreateTestWebContents(create_params));
  content::WebContentsTester::For(named_contents.get())
      ->NavigateAndCommit(GURL(kUrl1));

  content::RenderFrameHost* primary_main_frame =
      named_contents->GetPrimaryMainFrame();
  ASSERT_EQ("main_frame", primary_main_frame->GetFrameName());
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(primary_main_frame)
          ->AppendChild("subframe");
  ASSERT_NE(nullptr, subframe);
  content::RenderFrameHost* grandchild =
      content::RenderFrameHostTester::For(subframe)->AppendChild("grandchild");
  ASSERT_NE(nullptr, grandchild);
  // A subframe sharing the primary main frame's name: `FrameTree::FindByName()`
  // visits the root first, so `frame_name = "main_frame"` still resolves to the
  // primary main frame.
  content::RenderFrameHost* shadow_subframe =
      content::RenderFrameHostTester::For(primary_main_frame)
          ->AppendChild("main_frame");
  ASSERT_NE(nullptr, shadow_subframe);

  // Inner frame tree (attached inner `WebContents`): `FrameTree::FindByName()`
  // only searches the primary `FrameTree`, so frame names inside an inner
  // `WebContents` do not match.
  content::WebContents::CreateParams inner_create_params(profile());
  inner_create_params.main_frame_name = "inner_main";
  std::unique_ptr<content::WebContents> inner_contents(
      content::WebContentsTester::CreateTestWebContents(inner_create_params));
  content::WebContentsTester::For(inner_contents.get())
      ->NavigateAndCommit(GURL(kUrl2));
  content::RenderFrameHost* inner_main_frame =
      inner_contents->GetPrimaryMainFrame();
  ASSERT_EQ("inner_main", inner_main_frame->GetFrameName());
  content::RenderFrameHost* inner_child =
      content::RenderFrameHostTester::For(inner_main_frame)
          ->AppendChild("inner_child");
  ASSERT_NE(nullptr, inner_child);
  content::RenderFrameHost* inner_host =
      content::RenderFrameHostTester::For(primary_main_frame)
          ->AppendChild("inner_host");
  ASSERT_NE(nullptr, inner_host);
  named_contents->AttachInnerWebContents(std::move(inner_contents), inner_host,
                                         /*is_full_page=*/false);
  ASSERT_NE(primary_main_frame, inner_child->GetMainFrame());

  // 1. Default (null `frame_tree_node_id`, empty `frame_name`) -> primary main
  //    frame.
  {
    auto params = NavigateParamsForTest(GURL(kUrl3));
    EXPECT_TRUE(params.TargetsPrimaryMainFrameOf(*named_contents));
  }

  // 2. Explicit primary main frame `frame_tree_node_id` takes precedence even
  //    if `frame_name` matches a subframe.
  {
    auto params = NavigateParamsForTest(GURL(kUrl3));
    params.frame_tree_node_id = primary_main_frame->GetFrameTreeNodeId();
    params.frame_name = "subframe";
    EXPECT_TRUE(params.TargetsPrimaryMainFrameOf(*named_contents));
  }

  // 3. Explicit subframe `frame_tree_node_id` -> subframe.
  {
    auto params = NavigateParamsForTest(GURL(kUrl3));
    params.frame_tree_node_id = subframe->GetFrameTreeNodeId();
    EXPECT_FALSE(params.TargetsPrimaryMainFrameOf(*named_contents));
  }

  // 4. Null `frame_tree_node_id` with `frame_name` matching a direct or nested
  //    subframe -> subframe (and `navigation_ui_data` is left unset).
  {
    auto params = NavigateParamsForTest(GURL(kUrl3));
    params.frame_name = "subframe";
    EXPECT_FALSE(params.TargetsPrimaryMainFrameOf(*named_contents));
    EXPECT_EQ(nullptr,
              LoadURLParamsFromNavigateParams(named_contents.get(), &params)
                  .navigation_ui_data);
  }
  {
    auto params = NavigateParamsForTest(GURL(kUrl3));
    params.frame_name = "grandchild";
    EXPECT_FALSE(params.TargetsPrimaryMainFrameOf(*named_contents));
    EXPECT_EQ(nullptr,
              LoadURLParamsFromNavigateParams(named_contents.get(), &params)
                  .navigation_ui_data);
  }

  // 5. Null `frame_tree_node_id` with `frame_name` matching the primary main
  //    frame (even when a subframe shares the same name) -> primary main frame.
  {
    auto params = NavigateParamsForTest(GURL(kUrl3));
    params.frame_name = "main_frame";
    EXPECT_TRUE(params.TargetsPrimaryMainFrameOf(*named_contents));
    EXPECT_NE(nullptr,
              LoadURLParamsFromNavigateParams(named_contents.get(), &params)
                  .navigation_ui_data);
  }

  // 6. Null `frame_tree_node_id` with `frame_name` matching no frame in the
  //    primary `FrameTree` (or only inside an inner `WebContents`) -> falls
  //    back to primary main frame.
  {
    auto params = NavigateParamsForTest(GURL(kUrl3));
    params.frame_name = "nonexistent_frame";
    EXPECT_TRUE(params.TargetsPrimaryMainFrameOf(*named_contents));
    EXPECT_NE(nullptr,
              LoadURLParamsFromNavigateParams(named_contents.get(), &params)
                  .navigation_ui_data);
  }
  {
    auto params = NavigateParamsForTest(GURL(kUrl3));
    params.frame_name = "inner_main";
    EXPECT_TRUE(params.TargetsPrimaryMainFrameOf(*named_contents));
    EXPECT_NE(nullptr,
              LoadURLParamsFromNavigateParams(named_contents.get(), &params)
                  .navigation_ui_data);
  }
  {
    auto params = NavigateParamsForTest(GURL(kUrl3));
    params.frame_name = "inner_child";
    EXPECT_TRUE(params.TargetsPrimaryMainFrameOf(*named_contents));
    EXPECT_NE(nullptr,
              LoadURLParamsFromNavigateParams(named_contents.get(), &params)
                  .navigation_ui_data);
  }
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(BrowserNavigatorParamsUtilsTest, OverridesUserAgentOnAndroid) {
  ASSERT_NE(tab_android(), nullptr);
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       tab_android());
  ASSERT_EQ(TabAndroid::FromWebContents(web_contents()), tab_android());

  HostContentSettingsMap* content_settings =
      HostContentSettingsMapFactory::GetForProfile(profile());
  ASSERT_TRUE(content_settings);
  content_settings->SetContentSettingDefaultScope(
      GURL(kUrl1), GURL(kUrl1), ContentSettingsType::REQUEST_DESKTOP_SITE,
      CONTENT_SETTING_ALLOW);

  auto params = NavigateParamsForTest(GURL(kUrl1));
  EXPECT_EQ(LoadURLParamsFromNavigateParams(web_contents(), &params)
                .override_user_agent,
            content::NavigationController::UA_OVERRIDE_TRUE);
}

// Verifies that Android's `override_user_agent` stays `UA_OVERRIDE_INHERIT`
// when `frame_tree_node_id` explicitly names the primary main frame (so
// widening the main-frame check only affects `ChromeNavigationUIData`
// forwarding).
TEST_F(BrowserNavigatorParamsUtilsTest,
       DoesNotOverrideUserAgentForExplicitPrimaryMainFrameOnAndroid) {
  ASSERT_NE(tab_android(), nullptr);
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       tab_android());
  ASSERT_EQ(TabAndroid::FromWebContents(web_contents()), tab_android());

  HostContentSettingsMap* content_settings =
      HostContentSettingsMapFactory::GetForProfile(profile());
  ASSERT_TRUE(content_settings);
  content_settings->SetContentSettingDefaultScope(
      GURL(kUrl1), GURL(kUrl1), ContentSettingsType::REQUEST_DESKTOP_SITE,
      CONTENT_SETTING_ALLOW);

  auto params = NavigateParamsForTest(GURL(kUrl1));
  params.frame_tree_node_id =
      web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId();
  ASSERT_FALSE(params.frame_tree_node_id.is_null());

  auto load_url_params =
      LoadURLParamsFromNavigateParams(web_contents(), &params);
  EXPECT_NE(nullptr, load_url_params.navigation_ui_data);
  EXPECT_EQ(load_url_params.override_user_agent,
            content::NavigationController::UA_OVERRIDE_INHERIT);
}

TEST_F(BrowserNavigatorParamsUtilsTest,
       DoesNotOverrideUserAgentForSubframeNavigationsOnAndroid) {
  ASSERT_NE(tab_android(), nullptr);
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       tab_android());
  ASSERT_EQ(TabAndroid::FromWebContents(web_contents()), tab_android());

  HostContentSettingsMap* content_settings =
      HostContentSettingsMapFactory::GetForProfile(profile());
  content_settings->SetContentSettingDefaultScope(
      GURL(kUrl1), GURL(kUrl1), ContentSettingsType::REQUEST_DESKTOP_SITE,
      CONTENT_SETTING_ALLOW);

  // Navigate the outer frame using LoadURLParamsFromNavigateParams to naturally
  // establish UA_OVERRIDE_TRUE via the Java TabImpl.
  auto main_params = NavigateParamsForTest(GURL(kUrl1));
  auto main_load_url_params =
      LoadURLParamsFromNavigateParams(web_contents(), &main_params);
  EXPECT_EQ(main_load_url_params.override_user_agent,
            content::NavigationController::UA_OVERRIDE_TRUE);
  web_contents()->GetController().LoadURLWithParams(main_load_url_params);
  content::WebContentsTester::For(web_contents())->CommitPendingNavigation();
  ASSERT_TRUE(web_contents()
                  ->GetController()
                  .GetLastCommittedEntry()
                  ->GetIsOverridingUserAgent());

  // Create a child frame (subframe).
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  ASSERT_TRUE(subframe);
  // Initiate navigation parameters targeting the subframe.
  auto subframe_params = NavigateParamsForTest(GURL(kUrl1));
  subframe_params.frame_tree_node_id = subframe->GetFrameTreeNodeId();

  auto subframe_load_url_params =
      LoadURLParamsFromNavigateParams(web_contents(), &subframe_params);

  // Subframe navigations must inherit the outer frame's user agent override.
  EXPECT_EQ(subframe_load_url_params.override_user_agent,
            content::NavigationController::UA_OVERRIDE_INHERIT);

  // Validate that the outer frame maintains its user agent override setting.
  EXPECT_TRUE(web_contents()
                  ->GetController()
                  .GetLastCommittedEntry()
                  ->GetIsOverridingUserAgent());
}

DEFINE_JNI(TabAndroidTestHelper)
#endif  // BUILDFLAG(IS_ANDROID)
