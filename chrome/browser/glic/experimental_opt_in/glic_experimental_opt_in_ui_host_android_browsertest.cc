// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/experimental_opt_in/glic_experimental_opt_in_ui_host.h"

#include <string>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/glic/experimental_opt_in/glic_experimental_opt_in_ui_host_android.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_tab_added_waiter.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/browser_created_waiter.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/window_android.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

// JNI headers must be included after standard headers.
#include "chrome/browser/glic/android/jni_headers/GlicUiCoordinator_jni.h"

namespace glic {
namespace {

class MockGlicExperimentalOptInUIHostDelegate
    : public GlicExperimentalOptInUIHost::Delegate {
 public:
  MOCK_METHOD(void, OnUIClosed, (bool accepted), (override));
};

std::string GetCurrentSnackbarText(tabs::TabInterface* tab) {
  ui::WindowAndroid* window = tab->GetContents()->GetTopLevelNativeWindow();
  CHECK(window);
  JNIEnv* env = base::android::AttachCurrentThread();
  return Java_GlicUiCoordinator_getCurrentSnackbarTextForTesting(env, window);
}

// Returns the single popup-type browser window, or null if there isn't exactly
// one. Links opened from the opt-in dialog use
// `ui::mojom::WindowOpenDisposition::kNewPopup`, which on Android materializes
// as a Custom Tab hosted in its own popup BrowserWindowInterface rather than as
// a tab in the originating window.
BrowserWindowInterface* FindSolePopupWindow() {
  BrowserWindowInterface* popup = nullptr;
  for (BrowserWindowInterface* window : GetAllBrowserWindowInterfaces()) {
    if (window->GetType() != BrowserWindowInterface::Type::TYPE_POPUP) {
      continue;
    }
    if (popup) {
      return nullptr;  // More than one popup; the caller's assumption broke.
    }
    popup = window;
  }
  return popup;
}

}  // namespace

class GlicExperimentalOptInUIHostAndroidBrowserTest : public GlicBrowserTest {
 public:
  GlicExperimentalOptInUIHostAndroidBrowserTest() = default;
  ~GlicExperimentalOptInUIHostAndroidBrowserTest() override = default;
};

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       ShowAndSimulateAccept) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;

  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  // 1. Show the UI.
  host->Show(tab->GetContents());

  // 2. We expect the delegate to be notified with `accepted = true` after
  // the simulated close completes.
  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnUIClosed(true)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });

  // 3. Manually trigger the close (simulating user accepting the dialog).
  host->Close(/*accepted=*/true);

  // 4. Run the loop to wait for the PostTask to bounce back to the delegate.
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       ShowAndSimulateReject) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  // 1. Show the UI.
  host->Show(tab->GetContents());

  // 2. We expect the delegate to be notified with `accepted = false` after
  // the simulated close completes.
  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });

  // 3. Manually trigger the close (simulating user rejecting the dialog).
  host->Close(/*accepted=*/false);

  // 4. Run the loop to wait for the PostTask to bounce back to the delegate.
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       RecordsOptInDialogShowDuration) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  base::HistogramTester histogram_tester;

  host->Show(tab->GetContents());

  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });

  host->Close(/*accepted=*/false);
  run_loop.Run();

  histogram_tester.ExpectTotalCount(
      "Glic.ExperimentalTriggering.OptInDialog.ShowDuration", 1);
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       ShowAndSimulateDismissingDialog) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  // 1. Show the UI.
  host->Show(tab->GetContents());

  // 2. We expect the delegate to be notified with `accepted = false` after
  // the simulated close completes.
  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });

  // 3. Dismiss dialog.
  static_cast<GlicExperimentalOptInUIHostAndroid*>(host.get())
      ->SimulateDismissingForTesting();

  // 4. Run the loop to wait for the PostTask to bounce back to the delegate.
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       ShowCalledTwice) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  // 1. Show the UI for the first time.
  host->Show(tab->GetContents());

  // 2. Call Show again while it is already active. This should safely do
  // nothing.
  host->Show(tab->GetContents());

  // 3. We expect the delegate to be notified exactly once when the UI closes.
  // Because `delegate` is a StrictMock, any extra calls will inherently fail
  // the test.
  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });

  // 4. Manually dismiss the dialog.
  static_cast<GlicExperimentalOptInUIHostAndroid*>(host.get())
      ->SimulateDismissingForTesting();

  // 5. Wait for the async callback.
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       OpenLinkInNewTab_HttpUrl) {
  // Note: `embedded_test_server()` is already started by
  // GlicBrowserTest::SetUpOnMainThread(); starting it again would hit
  // DCHECK(!Started()).
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  host->Show(tab->GetContents());

  GURL target_url = embedded_test_server()->GetURL("/title1.html");

  const int tab_count_before = GetTabListInterface()->GetTabCount();
  const size_t window_count_before = GetAllBrowserWindowInterfaces().size();
  ASSERT_FALSE(FindSolePopupWindow());

  // 1. Set up an observer to catch the new WebContents (the Custom Tab)
  // being created and wait for it to navigate to our URL.
  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();
  BrowserCreatedWaiter popup_waiter;
  glic::GlicTestTabAddedWaiter tab_added_waiter(GetProfile());

  host->OpenLinkInNewTab(target_url);

  // 2. Wait for the popup window, its tab and its navigation.
  popup_waiter.Wait();
  tab_added_waiter.Wait();
  nav_observer.Wait();
  EXPECT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(target_url, nav_observer.last_navigation_url());

  // 3. The Custom Tab lives in its own popup window, so the originating
  // window's tab list is deliberately left untouched.
  EXPECT_EQ(tab_count_before, GetTabListInterface()->GetTabCount());
  EXPECT_EQ(window_count_before + 1, GetAllBrowserWindowInterfaces().size());

  // 4. The link really was opened somewhere. This assertion is the counterpart
  // to the one in OpenLinkInNewTab_NonHttpUrlIgnored: if popups ever stop being
  // created, this fails loudly rather than letting that test pass vacuously.
  BrowserWindowInterface* popup_window = FindSolePopupWindow();
  ASSERT_TRUE(popup_window);
  TabListInterface* popup_tabs = TabListInterface::From(popup_window);
  ASSERT_TRUE(popup_tabs);
  ASSERT_EQ(1, popup_tabs->GetTabCount());
  EXPECT_EQ(target_url,
            popup_tabs->GetTab(0)->GetContents()->GetLastCommittedURL());

  // 5. Clean teardown.
  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });

  static_cast<GlicExperimentalOptInUIHostAndroid*>(host.get())
      ->SimulateDismissingForTesting();
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       OpenLinkInNewTab_NonHttpUrlIgnored) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  host->Show(tab->GetContents());

  // Non-HTTP/HTTPS URLs should be ignored safely. Rejection is a synchronous
  // early return, so nothing can have been opened by the time this runs.
  const int tab_count_before = GetTabListInterface()->GetTabCount();
  const size_t window_count_before = GetAllBrowserWindowInterfaces().size();
  host->OpenLinkInNewTab(GURL("chrome://settings"));

  EXPECT_EQ(tab_count_before, GetTabListInterface()->GetTabCount());
  // No Custom Tab popup should have been spun up either. See
  // OpenLinkInNewTab_HttpUrl for the positive case this mirrors.
  EXPECT_EQ(window_count_before, GetAllBrowserWindowInterfaces().size());
  EXPECT_FALSE(FindSolePopupWindow());

  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });

  static_cast<GlicExperimentalOptInUIHostAndroid*>(host.get())
      ->SimulateDismissingForTesting();
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       OpensNewTabForDialog) {
  TabListInterface* tab_list = GetTabListInterface();
  tabs::TabInterface* original_tab = tab_list->GetActiveTab();
  ASSERT_TRUE(original_tab);
  const int tab_count_before = tab_list->GetTabCount();

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  content::WebContents* contents = host->GetOrCreateSuitableWebContents();
  ASSERT_TRUE(contents);

  // When the active tab is not a New Tab Page (the initial test tab starts at
  // about:blank), a brand new foreground NTP tab is opened rather than showing
  // over whatever the user was looking at.
  EXPECT_EQ(tab_count_before + 1, tab_list->GetTabCount());
  EXPECT_NE(original_tab->GetContents(), contents);
  ASSERT_TRUE(tab_list->GetActiveTab());
  EXPECT_EQ(tab_list->GetActiveTab()->GetContents(), contents);
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       ReusesActiveTabWhenAlreadyNtp) {
  TabListInterface* tab_list = GetTabListInterface();

  for (const char* ntp_url :
       {chrome::kChromeUINewTabURL, chrome::kChromeUINativeNewTabURL}) {
    SCOPED_TRACE(ntp_url);
    tabs::TabInterface* ntp_tab = tab_list->OpenTab(
        GURL(ntp_url), tab_list->GetTabCount(), /*foreground=*/true);
    ASSERT_TRUE(ntp_tab);
    ASSERT_EQ(ntp_tab, tab_list->GetActiveTab());
    const int tab_count_before = tab_list->GetTabCount();

    testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
    auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
    ASSERT_TRUE(host);

    content::WebContents* contents = host->GetOrCreateSuitableWebContents();
    ASSERT_TRUE(contents);

    // When the active tab is already an NTP (e.g. opened by the external
    // trigger intent foreground fallback), it is reused instead of opening a
    // duplicate NTP tab.
    EXPECT_EQ(tab_count_before, tab_list->GetTabCount());
    EXPECT_EQ(ntp_tab->GetContents(), contents);
    EXPECT_EQ(ntp_tab, tab_list->GetActiveTab());
  }
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       KeepsCreatedTabWhenDialogDismissed) {
  TabListInterface* tab_list = GetTabListInterface();
  const int tab_count_before = tab_list->GetTabCount();

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  content::WebContents* contents = host->GetOrCreateSuitableWebContents();
  ASSERT_TRUE(contents);
  ASSERT_EQ(tab_count_before + 1, tab_list->GetTabCount());

  host->Show(contents);

  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });
  static_cast<GlicExperimentalOptInUIHostAndroid*>(host.get())
      ->SimulateDismissingForTesting();
  run_loop.Run();

  // Dismissing the dialog leaves the user on the tab it was shown over.
  EXPECT_EQ(tab_count_before + 1, tab_list->GetTabCount());
  ASSERT_TRUE(tab_list->GetActiveTab());
  EXPECT_EQ(tab_list->GetActiveTab()->GetContents(), contents);
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       ReusesTabWhileDialogIsShowing) {
  TabListInterface* tab_list = GetTabListInterface();
  const int tab_count_before = tab_list->GetTabCount();

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  content::WebContents* first = host->GetOrCreateSuitableWebContents();
  ASSERT_TRUE(first);
  ASSERT_EQ(tab_count_before + 1, tab_list->GetTabCount());

  host->Show(first);

  // A second opt-in request arriving while the dialog is already up must reuse
  // the tab that was created for it. Show() ignores the contents in that case,
  // so creating another tab would strand it behind the dialog.
  content::WebContents* second = host->GetOrCreateSuitableWebContents();
  EXPECT_EQ(first, second);
  EXPECT_EQ(tab_count_before + 1, tab_list->GetTabCount());

  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });
  static_cast<GlicExperimentalOptInUIHostAndroid*>(host.get())
      ->SimulateDismissingForTesting();
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(
    GlicExperimentalOptInUIHostAndroidBrowserTest,
    ReturnsNullFromGetOrCreateSuitableWebContentsIfDialogShowingWithoutCreatedTab) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  const int tab_count_before = GetTabListInterface()->GetTabCount();

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  ASSERT_TRUE(host);

  // Show the dialog directly without calling GetOrCreateSuitableWebContents()
  // first, so dialog_tab_ is empty.
  host->Show(tab->GetContents());

  // While the dialog is showing, calling GetOrCreateSuitableWebContents()
  // should return null instead of creating another tab.
  EXPECT_FALSE(host->GetOrCreateSuitableWebContents());
  EXPECT_EQ(tab_count_before, GetTabListInterface()->GetTabCount());

  base::RunLoop run_loop;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&run_loop]() {
    run_loop.Quit();
  });
  static_cast<GlicExperimentalOptInUIHostAndroid*>(host.get())
      ->SimulateDismissingForTesting();
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       SnackbarTransitionsAcrossShowAcceptRejectAndDismiss) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  const std::string preparing_text = l10n_util::GetStringUTF8(
      IDS_ACTOR_NOTIFICATION_TITLE_PREPARING_TO_START_TASK);
  const std::string failed_text = l10n_util::GetStringUTF8(
      IDS_ACTOR_TASK_LIST_BUBBLE_ROW_FAILED_TASK_SUBTITLE);

  EXPECT_EQ(GetCurrentSnackbarText(tab), "");

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);

  // 1. Showing the opt-in dialog displays the preparing snackbar, and
  // accepting keeps the preparing snackbar without firing task failure.
  host->Show(tab->GetContents());
  EXPECT_EQ(GetCurrentSnackbarText(tab), preparing_text);

  {
    base::test::TestFuture<bool> closed_future;
    EXPECT_CALL(delegate, OnUIClosed(true)).WillOnce([&closed_future]() {
      closed_future.SetValue(true);
    });
    host->Close(/*accepted=*/true);
    EXPECT_TRUE(closed_future.Get());
  }
  EXPECT_EQ(GetCurrentSnackbarText(tab), preparing_text);

  // 2. Rejecting (`Close(false)`) flips the preparing snackbar to the failed
  // task snackbar.
  host->Show(tab->GetContents());
  EXPECT_EQ(GetCurrentSnackbarText(tab), preparing_text);

  {
    base::test::TestFuture<bool> closed_future;
    EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&closed_future]() {
      closed_future.SetValue(false);
    });
    host->Close(/*accepted=*/false);
    EXPECT_FALSE(closed_future.Get());
  }
  EXPECT_EQ(GetCurrentSnackbarText(tab), failed_text);

  // 3. Re-showing restores the preparing snackbar, and user dismissal replaces
  // it with the failed task snackbar.
  host->Show(tab->GetContents());
  EXPECT_EQ(GetCurrentSnackbarText(tab), preparing_text);

  {
    base::test::TestFuture<bool> closed_future;
    EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&closed_future]() {
      closed_future.SetValue(false);
    });
    static_cast<GlicExperimentalOptInUIHostAndroid*>(host.get())
        ->SimulateDismissingForTesting();
    EXPECT_FALSE(closed_future.Get());
  }
  EXPECT_EQ(GetCurrentSnackbarText(tab), failed_text);
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       EarlyShowFailureDoesNotShowUnsolicitedSnackbar) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  EXPECT_EQ(GetCurrentSnackbarText(tab), "");

  std::unique_ptr<content::WebContents> unattached_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(GetProfile()));

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);

  base::test::TestFuture<bool> closed_future;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&closed_future]() {
    closed_future.SetValue(false);
  });
  host->Show(unattached_contents.get());
  EXPECT_FALSE(closed_future.Get());
  EXPECT_EQ(GetCurrentSnackbarText(tab), "");
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBrowserTest,
                       StaysOpenWhenAnotherTabIsForegrounded) {
  TabListInterface* tab_list = GetTabListInterface();
  tabs::TabInterface* tab = tab_list->GetActiveTab();
  const std::string failed_text = l10n_util::GetStringUTF8(
      IDS_ACTOR_TASK_LIST_BUBBLE_ROW_FAILED_TASK_SUBTITLE);

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  host->Show(tab->GetContents());

  // Foregrounding another tab behind the dialog (e.g. via an external trigger
  // intent) must neither close the dialog nor report it as declined. The
  // StrictMock delegate fails the test if OnUIClosed() runs here.
  tabs::TabInterface* other_tab = tab_list->OpenTab(
      GURL(url::kAboutBlankURL), tab_list->GetTabCount(), /*foreground=*/true);
  ASSERT_TRUE(other_tab);
  ASSERT_EQ(other_tab, tab_list->GetActiveTab());
  EXPECT_NE(GetCurrentSnackbarText(other_tab), failed_text);

  // The still-showing dialog can be accepted.
  base::test::TestFuture<bool> closed_future;
  EXPECT_CALL(delegate, OnUIClosed(true)).WillOnce([&closed_future]() {
    closed_future.SetValue(true);
  });
  host->Close(/*accepted=*/true);
  EXPECT_TRUE(closed_future.Get());
}

// Covers the <600dp bottom-sheet presentation, which is off by default while
// the transition into the Glic bottom sheet is finalized (b/586590010). On
// >=600dp windows this still presents as a modal dialog.
class GlicExperimentalOptInUIHostAndroidBottomSheetBrowserTest
    : public GlicExperimentalOptInUIHostAndroidBrowserTest {
 public:
  GlicExperimentalOptInUIHostAndroidBottomSheetBrowserTest() {
    feature_list_.InitAndEnableFeature(
        features::kGlicExperimentalOptInBottomSheet);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBottomSheetBrowserTest,
                       ShowAndAccept) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  host->Show(tab->GetContents());

  base::test::TestFuture<bool> closed_future;
  EXPECT_CALL(delegate, OnUIClosed(true)).WillOnce([&closed_future]() {
    closed_future.SetValue(true);
  });
  host->Close(/*accepted=*/true);
  EXPECT_TRUE(closed_future.Get());
}

IN_PROC_BROWSER_TEST_F(GlicExperimentalOptInUIHostAndroidBottomSheetBrowserTest,
                       ShowAndDismiss) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  testing::StrictMock<MockGlicExperimentalOptInUIHostDelegate> delegate;
  auto host = GlicExperimentalOptInUIHost::Create(GetProfile(), &delegate);
  host->Show(tab->GetContents());

  base::test::TestFuture<bool> closed_future;
  EXPECT_CALL(delegate, OnUIClosed(false)).WillOnce([&closed_future]() {
    closed_future.SetValue(false);
  });
  static_cast<GlicExperimentalOptInUIHostAndroid*>(host.get())
      ->SimulateDismissingForTesting();
  EXPECT_FALSE(closed_future.Get());
}

}  // namespace glic
