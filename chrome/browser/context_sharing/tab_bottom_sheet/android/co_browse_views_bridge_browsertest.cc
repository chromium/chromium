// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_sharing/tab_bottom_sheet/android/co_browse_views_bridge.h"

#include "base/android/android_info.h"
#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/co_browse_container_type.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/tab_bottom_sheet_client_type.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/test_jni_headers/TestCoBrowseComponentProvider_jni.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"
#include "url/gurl.h"

namespace context_sharing {

namespace {

// `TestCoBrowseComponentProvider` implements `CoBrowseComponentProvider`; JNI
// mirror types have a flat hierarchy.
jni_zero::ScopedJavaLocalRef<JCoBrowseComponentProvider> CreateTestProvider(
    JNIEnv* env) {
  return TestCoBrowseComponentProviderJni::New(env)
      .As<JCoBrowseComponentProvider>();
}

}  // namespace

class CoBrowseViewsBridgeBrowserTest : public PlatformBrowserTest {
 public:
  CoBrowseViewsBridgeBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(chrome::android::kTabBottomSheet);
  }
  ~CoBrowseViewsBridgeBrowserTest() override = default;

  void SetUpOnMainThread() override {
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_S) {
      GTEST_SKIP() << "CoBrowseViewsBridgeBrowserTest requires Android S+";
    }
    PlatformBrowserTest::SetUpOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;

  void SetUpDefaultCommandLine(base::CommandLine* command_line) override {
    PlatformBrowserTest::SetUpDefaultCommandLine(command_line);
    // Disable the first-run experience (FRE) so that when a function under
    // test launches an Intent for ChromeTabbedActivity, ChromeTabbedActivity
    // will be shown instead of FirstRunActivity.
    command_line->AppendSwitch("disable-fre");
  }
};

IN_PROC_BROWSER_TEST_F(
    CoBrowseViewsBridgeBrowserTest,
    OnTabInsertedProactivelyCreatesViewsWhenWebContentsNull) {
  TabListInterface* tab_list1 = GetTabListInterface();
  ASSERT_TRUE(tab_list1);
  tabs::TabInterface* tab1 = tab_list1->GetActiveTab();
  ASSERT_TRUE(tab1);

  // Wait for the native window to be attached to the tab's WebContents.
  ASSERT_TRUE(base::test::RunUntil([tab1]() {
    return tab1->GetContents()->GetTopLevelNativeWindow() != nullptr;
  }));

  // 1. Create 2 tabs in the first window.
  std::unique_ptr<content::WebContents> wc2 = content::WebContents::Create(
      content::WebContents::CreateParams(GetProfile()));
  tabs::TabInterface* tab2 = tab_list1->InsertWebContentsAt(
      /*index=*/1, std::move(wc2), /*should_pin=*/false, std::nullopt);
  ASSERT_TRUE(tab2);

  // 2. Create a second window asynchronously.
  base::test::TestFuture<BrowserWindowInterface*> future;
  CreateBrowserWindow(
      BrowserWindowCreateParams(*GetProfile(), /*from_user_gesture=*/false),
      future.GetCallback());
  BrowserWindowInterface* window2 = future.Get();
  ASSERT_TRUE(window2);
  TabListInterface* tab_list2 = TabListInterface::From(window2);
  ASSERT_TRUE(tab_list2);

  // 3. Create the provider.
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JCoBrowseComponentProvider> provider =
      CreateTestProvider(env);

  // 4. Create CoBrowseViewsBridge on tab1.
  CoBrowseViewsBridge views_bridge(*tab1, TabBottomSheetClientType::kUnknown,
                                   CoBrowseContainerType::kBottomSheet,
                                   provider, /*enable_pinch_to_zoom=*/false,
                                   kColorSidePanelContentBackground,
                                   ui::kColorSysSurface1);

  // 5. Set web contents to nullptr (inactive state, placeholder is shown).
  views_bridge.SetWebContents(nullptr, /*request_focus=*/false);
  jni_zero::ScopedJavaLocalRef<JCoBrowseViews> j_views_before =
      views_bridge.GetCoBrowseViews();
  ASSERT_FALSE(j_views_before.is_null());

  // 6. Move tab1 to the second window.
  tab_list1->MoveTabToWindow(tab1->GetHandle(), window2->GetSessionID(), 0);

  // 7. Verify the Java views were proactively recreated on the new window
  // (which means j_views_before and j_views_after refer to different Java
  // objects).
  jni_zero::ScopedJavaLocalRef<JCoBrowseViews> j_views_after =
      views_bridge.GetCoBrowseViews();
  ASSERT_FALSE(j_views_after.is_null());
  EXPECT_FALSE(j_views_before.IsSameObject(env, j_views_after));
}

IN_PROC_BROWSER_TEST_F(CoBrowseViewsBridgeBrowserTest,
                       OnTabInsertedDoesNotCreateViewsBeforeSetWebContents) {
  TabListInterface* tab_list1 = GetTabListInterface();
  ASSERT_TRUE(tab_list1);
  tabs::TabInterface* tab1 = tab_list1->GetActiveTab();
  ASSERT_TRUE(tab1);

  // Wait for the native window to be attached to the tab's `WebContents`.
  ASSERT_TRUE(base::test::RunUntil([tab1]() {
    return tab1->GetContents()->GetTopLevelNativeWindow() != nullptr;
  }));

  // 1. Create 2 tabs in the first window.
  std::unique_ptr<content::WebContents> wc2 = content::WebContents::Create(
      content::WebContents::CreateParams(GetProfile()));
  tabs::TabInterface* tab2 = tab_list1->InsertWebContentsAt(
      /*index=*/1, std::move(wc2), /*should_pin=*/false, std::nullopt);
  ASSERT_TRUE(tab2);

  // 2. Create a second window asynchronously.
  base::test::TestFuture<BrowserWindowInterface*> future;
  CreateBrowserWindow(
      BrowserWindowCreateParams(*GetProfile(), /*from_user_gesture=*/false),
      future.GetCallback());
  BrowserWindowInterface* window2 = future.Get();
  ASSERT_TRUE(window2);
  TabListInterface* tab_list2 = TabListInterface::From(window2);
  ASSERT_TRUE(tab_list2);

  // 3. Create the provider.
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JCoBrowseComponentProvider> provider =
      CreateTestProvider(env);

  // 4. Create `CoBrowseViewsBridge` on `tab1` without calling
  // `SetWebContents()` or `CreateCoBrowseViews()`.
  CoBrowseViewsBridge views_bridge(*tab1, TabBottomSheetClientType::kUnknown,
                                   CoBrowseContainerType::kBottomSheet,
                                   provider, /*enable_pinch_to_zoom=*/false,
                                   kColorSidePanelContentBackground,
                                   ui::kColorSysSurface1);
  EXPECT_TRUE(views_bridge.GetCoBrowseViews().is_null());

  // 5. Move `tab1` to the second window.
  tab_list1->MoveTabToWindow(tab1->GetHandle(), window2->GetSessionID(), 0);

  // 6. Verify Java views are still null after moving to the new window.
  EXPECT_TRUE(views_bridge.GetCoBrowseViews().is_null());
}

IN_PROC_BROWSER_TEST_F(CoBrowseViewsBridgeBrowserTest,
                       LoadingPlaceholderCloseRunsCallback) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);
  tabs::TabInterface* tab = tab_list->GetActiveTab();
  ASSERT_TRUE(tab);

  ASSERT_TRUE(base::test::RunUntil([tab]() {
    return tab->GetContents()->GetTopLevelNativeWindow() != nullptr;
  }));

  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JCoBrowseComponentProvider> provider =
      CreateTestProvider(env);

  int close_count = 0;
  CoBrowseViewsBridge views_bridge(
      *tab, TabBottomSheetClientType::kUnknown,
      CoBrowseContainerType::kBottomSheet, provider,
      /*enable_pinch_to_zoom=*/false, kColorSidePanelContentBackground,
      ui::kColorSysSurface1,
      base::BindLambdaForTesting([&close_count]() { ++close_count; }));

  views_bridge.SetIsLoading(true);
  views_bridge.SetWebContents(nullptr, /*request_focus=*/false);
  ASSERT_FALSE(views_bridge.GetCoBrowseViews().is_null());

  // Clicking close on the Java placeholder runs the native closure.
  TestCoBrowseComponentProviderJni::clickLoadingPlaceholderClose(env);
  EXPECT_EQ(1, close_count);

  views_bridge.SetIsLoading(false);
}

IN_PROC_BROWSER_TEST_F(CoBrowseViewsBridgeBrowserTest,
                       EmptyPlaceholderFollowsActiveTab) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);
  tabs::TabInterface* tab1 = tab_list->GetActiveTab();
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(base::test::RunUntil([tab1]() {
    return tab1->GetContents()->GetTopLevelNativeWindow() != nullptr;
  }));

  std::unique_ptr<content::WebContents> wc2 = content::WebContents::Create(
      content::WebContents::CreateParams(GetProfile()));
  tabs::TabInterface* tab2 = tab_list->InsertWebContentsAt(
      /*index=*/1, std::move(wc2), /*should_pin=*/false, std::nullopt);
  ASSERT_TRUE(tab2);
  ASSERT_TRUE(base::test::RunUntil([tab2]() {
    return tab2->GetContents()->GetTopLevelNativeWindow() != nullptr;
  }));
  tab_list->ActivateTab(tab1->GetHandle());
  ASSERT_TRUE(tab1->IsActivated());
  ASSERT_FALSE(tab2->IsActivated());

  JNIEnv* env = jni_zero::AttachCurrentThread();
  TestCoBrowseComponentProviderJni::setUsePlaceholderForTesting(env, true);
  base::ScopedClosureRunner reset_placeholder(base::BindOnce([]() {
    TestCoBrowseComponentProviderJni::setUsePlaceholderForTesting(
        jni_zero::AttachCurrentThread(), false);
  }));

  // Views created for an inactive tab with null WebContents do not show the
  // empty placeholder once loading finishes.
  CoBrowseViewsBridge tab2_views_bridge(
      *tab2, TabBottomSheetClientType::kUnknown,
      CoBrowseContainerType::kSidePanel, CreateTestProvider(env),
      /*enable_pinch_to_zoom=*/false, kColorSidePanelContentBackground,
      ui::kColorSysSurface1);
  tab2_views_bridge.SetIsLoading(true);
  ASSERT_TRUE(tab2_views_bridge.CreateCoBrowseViews(nullptr,
                                                    /*request_focus=*/false));
  tab2_views_bridge.SetIsLoading(false);
  EXPECT_FALSE(tab2_views_bridge.IsEmptyPlaceholderVisibleForTesting());

  // Views created for the active tab with null WebContents immediately show
  // the empty placeholder without an extra SetWebContents() call.
  std::unique_ptr<content::WebContents> panel_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(GetProfile()));
  CoBrowseViewsBridge tab1_views_bridge(
      *tab1, TabBottomSheetClientType::kUnknown,
      CoBrowseContainerType::kSidePanel, CreateTestProvider(env),
      /*enable_pinch_to_zoom=*/false, kColorSidePanelContentBackground,
      ui::kColorSysSurface1);
  ASSERT_TRUE(tab1_views_bridge.CreateCoBrowseViews(nullptr,
                                                    /*request_focus=*/false));
  EXPECT_TRUE(tab1_views_bridge.IsEmptyPlaceholderVisibleForTesting());

  // Attach WebContents while tab1 is active, then switch to tab2 and detach
  // tab1's WebContents: tab1's views must not show the empty placeholder.
  tab1_views_bridge.SetWebContents(panel_contents.get(),
                                   /*request_focus=*/false);
  EXPECT_FALSE(tab1_views_bridge.IsEmptyPlaceholderVisibleForTesting());

  tab_list->ActivateTab(tab2->GetHandle());
  ASSERT_FALSE(tab1->IsActivated());
  ASSERT_TRUE(tab2->IsActivated());
  EXPECT_TRUE(tab2_views_bridge.IsEmptyPlaceholderVisibleForTesting());

  tab1_views_bridge.SetWebContents(nullptr, /*request_focus=*/false);
  EXPECT_FALSE(tab1_views_bridge.IsEmptyPlaceholderVisibleForTesting());

  // Switching back to tab1 shows tab1's empty placeholder and hides tab2's.
  tab_list->ActivateTab(tab1->GetHandle());
  ASSERT_TRUE(tab1->IsActivated());
  ASSERT_FALSE(tab2->IsActivated());
  EXPECT_TRUE(tab1_views_bridge.IsEmptyPlaceholderVisibleForTesting());
  EXPECT_FALSE(tab2_views_bridge.IsEmptyPlaceholderVisibleForTesting());

  // SetIsLoading(false) on a deactivated tab must not show the placeholder.
  tab2_views_bridge.SetIsLoading(true);
  tab2_views_bridge.SetIsLoading(false);
  EXPECT_FALSE(tab2_views_bridge.IsEmptyPlaceholderVisibleForTesting());

  // WebContentsDestroyed() on a deactivated tab must not show the placeholder.
  tab1_views_bridge.SetWebContents(panel_contents.get(),
                                   /*request_focus=*/false);
  EXPECT_FALSE(tab1_views_bridge.IsEmptyPlaceholderVisibleForTesting());
  tab_list->ActivateTab(tab2->GetHandle());
  ASSERT_FALSE(tab1->IsActivated());
  ASSERT_TRUE(tab2->IsActivated());
  EXPECT_TRUE(tab2_views_bridge.IsEmptyPlaceholderVisibleForTesting());
  panel_contents.reset();
  EXPECT_FALSE(tab1_views_bridge.HasJavaWebContentsForTesting());
  EXPECT_FALSE(tab1_views_bridge.IsEmptyPlaceholderVisibleForTesting());

  // SetWebContents(nullptr) arriving inside the tab model's willSet phase
  // (after OnTabWillDeactivate, while IsActivated() still returns true) must
  // not raise the active flag back to true and show the empty placeholder.
  bool will_deactivate_called = false;
  base::CallbackListSubscription will_deactivate_sub =
      tab2->RegisterWillDeactivate(
          base::BindLambdaForTesting([&](tabs::TabInterface* tab) {
            will_deactivate_called = true;
            EXPECT_TRUE(tab->IsActivated());
            tab2_views_bridge.SetWebContents(nullptr, /*request_focus=*/false);
            EXPECT_FALSE(
                tab2_views_bridge.IsEmptyPlaceholderVisibleForTesting());
          }));
  tab_list->ActivateTab(tab1->GetHandle());
  EXPECT_TRUE(will_deactivate_called);
  EXPECT_FALSE(tab2_views_bridge.IsEmptyPlaceholderVisibleForTesting());
  EXPECT_TRUE(tab1_views_bridge.IsEmptyPlaceholderVisibleForTesting());
}

IN_PROC_BROWSER_TEST_F(CoBrowseViewsBridgeBrowserTest,
                       ToolbarWebContentsLifecycleAndWindowMove) {
  TabListInterface* tab_list1 = GetTabListInterface();
  ASSERT_TRUE(tab_list1);
  tabs::TabInterface* tab1 = tab_list1->GetActiveTab();
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(base::test::RunUntil([tab1]() {
    return tab1->GetContents()->GetTopLevelNativeWindow() != nullptr;
  }));

  // Keep a second tab in window 1 so moving tab1 to window 2 does not close
  // window 1.
  std::unique_ptr<content::WebContents> wc2 = content::WebContents::Create(
      content::WebContents::CreateParams(GetProfile()));
  tabs::TabInterface* tab2 = tab_list1->InsertWebContentsAt(
      /*index=*/1, std::move(wc2), /*should_pin=*/false, std::nullopt);
  ASSERT_TRUE(tab2);

  base::test::TestFuture<BrowserWindowInterface*> future;
  chrome_test_utils::CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(*GetProfile(), /*from_user_gesture=*/false),
      future.GetCallback());
  BrowserWindowInterface* window2 = future.Get();
  ASSERT_TRUE(window2);

  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JCoBrowseComponentProvider> provider =
      CreateTestProvider(env);

  CoBrowseViewsBridge views_bridge(
      *tab1, TabBottomSheetClientType::kContextualTasks,
      CoBrowseContainerType::kSidePanel, provider,
      /*enable_pinch_to_zoom=*/false, kColorSidePanelContentBackground,
      ui::kColorSysSurface1);

  std::unique_ptr<content::WebContents> toolbar_wc =
      content::WebContents::Create(
          content::WebContents::CreateParams(GetProfile()));

  // Setting toolbar WebContents before views are created replays on creation.
  views_bridge.SetToolbarWebContents(toolbar_wc.get());
  views_bridge.SetWebContents(nullptr, /*request_focus=*/false);
  jni_zero::ScopedJavaLocalRef<JCoBrowseViews> j_views_before =
      views_bridge.GetCoBrowseViews();
  ASSERT_FALSE(j_views_before.is_null());
  EXPECT_TRUE(views_bridge.HasJavaToolbarWebContentsForTesting());

  // Moving tab1 to window2 recreates CoBrowseViews and re-attaches the toolbar.
  tab_list1->MoveTabToWindow(tab1->GetHandle(), window2->GetSessionID(), 0);
  jni_zero::ScopedJavaLocalRef<JCoBrowseViews> j_views_after =
      views_bridge.GetCoBrowseViews();
  ASSERT_FALSE(j_views_after.is_null());
  EXPECT_FALSE(j_views_before.IsSameObject(env, j_views_after));
  EXPECT_TRUE(views_bridge.HasJavaToolbarWebContentsForTesting());

  // Explicitly detaching clears the Java toolbar WebContents reference and
  // detaches the WebContents from its top-level native window.
  views_bridge.SetToolbarWebContents(nullptr);
  EXPECT_FALSE(views_bridge.HasJavaToolbarWebContentsForTesting());
  EXPECT_EQ(nullptr, toolbar_wc->GetTopLevelNativeWindow());

  // Re-attaching and then destroying the toolbar WebContents notifies
  // AuxiliaryWebContentsObserver::WebContentsDestroyed() and clears Java state.
  views_bridge.SetToolbarWebContents(toolbar_wc.get());
  EXPECT_TRUE(views_bridge.HasJavaToolbarWebContentsForTesting());
  toolbar_wc.reset();
  EXPECT_FALSE(views_bridge.HasJavaToolbarWebContentsForTesting());
}

IN_PROC_BROWSER_TEST_F(CoBrowseViewsBridgeBrowserTest,
                       ScrimReplaysOnCreateSuppressesFocusAndWindowMove) {
  TabListInterface* tab_list1 = GetTabListInterface();
  ASSERT_TRUE(tab_list1);
  tabs::TabInterface* tab1 = tab_list1->GetActiveTab();
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(base::test::RunUntil([tab1]() {
    return tab1->GetContents()->GetTopLevelNativeWindow() != nullptr;
  }));
  // Ensure `tab1` hosts a regular ContentView (not a native NTP) and holds
  // focus before creating `window2`, so the focus-suppression check runs
  // against the active window.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(tab1->GetContents(),
                                               GURL("about:blank")));
  ui::ViewAndroid* tab1_view = tab1->GetContents()->GetNativeView();
  ASSERT_TRUE(tab1_view);
  tab1_view->RequestFocus();
  ASSERT_TRUE(
      base::test::RunUntil([tab1_view]() { return tab1_view->HasFocus(); }));

  JNIEnv* env = jni_zero::AttachCurrentThread();
  TestCoBrowseComponentProviderJni::setUseScrimForTesting(env, true);
  base::ScopedClosureRunner reset_scrim(base::BindOnce([]() {
    TestCoBrowseComponentProviderJni::setUseScrimForTesting(
        jni_zero::AttachCurrentThread(), false);
  }));
  jni_zero::ScopedJavaLocalRef<JCoBrowseComponentProvider> provider =
      CreateTestProvider(env);

  std::unique_ptr<content::WebContents> main_wc = content::WebContents::Create(
      content::WebContents::CreateParams(GetProfile()));
  CoBrowseViewsBridge views_bridge(
      *tab1, TabBottomSheetClientType::kContextualTasks,
      CoBrowseContainerType::kSidePanel, provider,
      /*enable_pinch_to_zoom=*/false, kColorSidePanelContentBackground,
      ui::kColorSysSurface1);

  // Setting scrim visibility before views are created replays on creation and
  // suppresses `request_focus=true` so `main_wc` does not steal or clear focus
  // from `tab1`'s active ContentView.
  views_bridge.SetScrimVisible(true);
  views_bridge.SetWebContents(main_wc.get(), /*request_focus=*/true);
  jni_zero::ScopedJavaLocalRef<JCoBrowseViews> j_views_before =
      views_bridge.GetCoBrowseViews();
  ASSERT_FALSE(j_views_before.is_null());
  EXPECT_TRUE(views_bridge.IsJavaScrimVisibleForTesting());
  EXPECT_TRUE(tab1_view->HasFocus());
  ASSERT_TRUE(main_wc->GetNativeView());
  EXPECT_FALSE(main_wc->GetNativeView()->HasFocus());

  // Keep a second tab in window 1 so moving tab1 to window 2 does not close
  // window 1.
  std::unique_ptr<content::WebContents> wc2 = content::WebContents::Create(
      content::WebContents::CreateParams(GetProfile()));
  tabs::TabInterface* tab2 = tab_list1->InsertWebContentsAt(
      /*index=*/1, std::move(wc2), /*should_pin=*/false, std::nullopt);
  ASSERT_TRUE(tab2);

  base::test::TestFuture<BrowserWindowInterface*> future;
  chrome_test_utils::CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(*GetProfile(), /*from_user_gesture=*/false),
      future.GetCallback());
  BrowserWindowInterface* window2 = future.Get();
  ASSERT_TRUE(window2);

  // Moving tab1 to window2 recreates CoBrowseViews and preserves scrim
  // visibility.
  tab_list1->MoveTabToWindow(tab1->GetHandle(), window2->GetSessionID(), 0);
  jni_zero::ScopedJavaLocalRef<JCoBrowseViews> j_views_after =
      views_bridge.GetCoBrowseViews();
  ASSERT_FALSE(j_views_after.is_null());
  EXPECT_FALSE(j_views_before.IsSameObject(env, j_views_after));
  EXPECT_TRUE(views_bridge.IsJavaScrimVisibleForTesting());

  views_bridge.SetScrimVisible(false);
  EXPECT_FALSE(views_bridge.IsJavaScrimVisibleForTesting());
  views_bridge.SetWebContents(nullptr, /*request_focus=*/false);

  // When a non-null provider declines to create a scrim (returns null), the
  // scrim stays hidden.
  TestCoBrowseComponentProviderJni::setUseScrimForTesting(env, false);
  jni_zero::ScopedJavaLocalRef<JCoBrowseComponentProvider> no_scrim_provider =
      CreateTestProvider(env);
  CoBrowseViewsBridge no_scrim_bridge(
      *tab1, TabBottomSheetClientType::kContextualTasks,
      CoBrowseContainerType::kSidePanel, no_scrim_provider,
      /*enable_pinch_to_zoom=*/false, kColorSidePanelContentBackground,
      ui::kColorSysSurface1);
  no_scrim_bridge.SetScrimVisible(true);
  no_scrim_bridge.SetWebContents(main_wc.get(), /*request_focus=*/true);
  EXPECT_FALSE(no_scrim_bridge.IsJavaScrimVisibleForTesting());
  no_scrim_bridge.SetWebContents(nullptr, /*request_focus=*/false);
}

}  // namespace context_sharing
