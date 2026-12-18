// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/identity/web_auth_flow.h"

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/identity/web_auth_flow_info_bar_delegate.h"
#include "chrome/browser/extensions/browser_window_util.h"
#include "chrome/browser/infobars/infobar_features.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/test/browser_event_waiter.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/confirm_infobar_delegate.h"
#include "components/infobars/core/infobar.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/base/ui_base_types.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/sessions/session_restore.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/test/test_support_jni_headers/PopupCreatorImpl_jni.h"
#endif

namespace extensions {

namespace {

// The acceptable margin of error (in dips) when comparing requested and actual
// window bounds. On Android, this counters the rounding error during dip->px
// conversion.
constexpr int kBoundsToleranceDip = BUILDFLAG(IS_ANDROID) ? 2 : 0;

// Returns whether `window` can be placed at requested bounds. On Android,
// requested bounds are only applied when the window can be resized (e.g. the
// SDK supports the window bounds API and the window is in desktop windowing
// mode).
bool CanApplyRequestedBounds(BrowserWindowInterface* window) {
#if BUILDFLAG(IS_ANDROID)
  ui::WindowResizePrecheckResult result;
  return window->GetWindow()->CanResize(result);
#else
  return true;
#endif
}

}  // namespace

class MockWebAuthFlowDelegate : public WebAuthFlow::Delegate {
 public:
  MOCK_METHOD(void, OnAuthFlowURLChange, (const GURL&), (override));
  MOCK_METHOD(void, OnAuthFlowTitleChange, (const std::string&), (override));
  MOCK_METHOD(void, OnAuthFlowFailure, (WebAuthFlow::Failure), (override));
};

class WebAuthFlowTestNavigationObserver
    : public content::TestNavigationObserver {
 public:
  explicit WebAuthFlowTestNavigationObserver(const GURL& url)
      : content::TestNavigationObserver(url) {
    StartWatchingNewWebContents();
  }

  void WaitForWindow(WebAuthFlow* flow) {
#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
    // On Android, wait for the window to be created.
    base::test::TestFuture<void> future;
    flow->SetPopupDisplayedCallbackForTesting(future.GetCallback());
    EXPECT_TRUE(future.Wait());
#endif
    // Wait for navigation on all platforms.
    Wait();
  }
};

class WebAuthFlowBrowserTest : public PlatformBrowserTest {
 public:
#if BUILDFLAG(IS_ANDROID)
  void SetUpCommandLine(base::CommandLine* command_line) override {
    PlatformBrowserTest::SetUpCommandLine(command_line);

    command_line->AppendSwitch("disable-fre");
  }
#endif

  void SetUpOnMainThread() override {
    PlatformBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());

    // Delete the flow early if OnAuthFlowFailure is called. Simulates real
    // usages.
    ON_CALL(mock(), OnAuthFlowFailure(testing::_))
        .WillByDefault(
            [this](WebAuthFlow::Failure failure) { DeleteWebAuthFlow(); });
  }

  void DeleteWebAuthFlow() {
    DCHECK(web_auth_flow_);
    // Delete the web auth flow (uses DeleteSoon).
    web_auth_flow_.release()->DetachDelegateAndDelete();
  }

  void TearDownOnMainThread() override {
    // Ensures any timer tasks finish.
    if (timeout_task_runner_) {
      timeout_task_runner_->FastForwardUntilNoTasksRemain();
    }
    if (web_auth_flow_) {
      DeleteWebAuthFlow();
    }
    // Ensures `web_auth_flow_` is deleted before teardown. This cannot be run
    // in |DeleteWebAuthFlow| as it can be called from `timeout_task_runner_`'s
    // loop.
    base::RunLoop().RunUntilIdle();
    PlatformBrowserTest::TearDownOnMainThread();
  }

  void StartWebAuthFlow(
      const GURL& url,
      WebAuthFlow::Mode mode = WebAuthFlow::Mode::INTERACTIVE,
      Profile* profile = nullptr,
      WebAuthFlow::AbortOnLoad abort_on_load_for_non_interactive =
          WebAuthFlow::AbortOnLoad::kYes,
      std::optional<base::TimeDelta> timeout_for_non_interactive = std::nullopt,
      std::optional<gfx::Rect> popup_bounds = std::nullopt,
      std::optional<url::Origin> initiator_origin = std::nullopt) {
    if (!profile) {
      profile = GetProfile();
    }

    web_auth_flow_ = std::make_unique<WebAuthFlow>(
        &mock_web_auth_flow_delegate_, profile, url, mode,
        /*user_gesture=*/true, std::move(initiator_origin),
        abort_on_load_for_non_interactive, timeout_for_non_interactive,
        popup_bounds);

    timeout_task_runner_ = base::MakeRefCounted<base::TestMockTimeTaskRunner>();
    web_auth_flow_->SetClockForTesting(timeout_task_runner_->GetMockTickClock(),
                                       timeout_task_runner_);
    web_auth_flow_->Start();
  }

  WebAuthFlow* web_auth_flow() { return web_auth_flow_.get(); }

  content::WebContents* web_contents() {
    if (!web_auth_flow_) {
      return nullptr;
    }
    return web_auth_flow_->web_contents();
  }

  ConfirmInfoBarDelegate* GetInfoBarDelegate() {
    if (!web_contents()) {
      return nullptr;
    }
    auto* manager =
        infobars::ContentInfoBarManager::FromWebContents(web_contents());
    if (!manager) {
      return nullptr;
    }
    for (infobars::InfoBar* infobar : manager->infobars()) {
      if (infobar->delegate()->GetIdentifier() ==
          infobars::InfoBarDelegate::
              EXTENSIONS_WEB_AUTH_FLOW_INFOBAR_DELEGATE) {
        return infobar->delegate()->AsConfirmInfoBarDelegate();
      }
    }
    return nullptr;
  }

  BrowserWindowInterface* GetFirstActivatedBrowser() {
    BrowserWindowInterface* first_activated_browser = nullptr;
    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [&first_activated_browser](
            BrowserWindowInterface* browser_window_interface) {
          // The first activated browser is the one at the end of the vector.
          first_activated_browser = browser_window_interface;
          return true;
        });
    return first_activated_browser;
  }

#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  void CloseBrowserSynchronously(BrowserWindowInterface* browser) {
    BrowserEventWaiter waiter(BrowserEventWaiter::Event::CLOSED, browser);
    browser->GetWindow()->Close();
  }
#endif

  MockWebAuthFlowDelegate& mock() { return mock_web_auth_flow_delegate_; }

  scoped_refptr<base::TestMockTimeTaskRunner> timeout_task_runner() {
    return timeout_task_runner_;
  }

 private:
  std::unique_ptr<WebAuthFlow> web_auth_flow_;
  MockWebAuthFlowDelegate mock_web_auth_flow_delegate_;
  scoped_refptr<base::TestMockTimeTaskRunner> timeout_task_runner_;
};

class WebAuthFlowInBrowserTabParamBrowserTest : public WebAuthFlowBrowserTest {
 public:
  bool JsRedirectToUrl(const GURL& url) {
    content::TestNavigationObserver redirect_observer(url);
    redirect_observer.WatchExistingWebContents();
    const std::string script =
        base::StringPrintf("window.location.href = '%s'", url.spec().c_str());
    bool result = content::ExecJs(web_contents(), script);
    if (result) {
      redirect_observer.Wait();
    }
    return result;
  }
};

IN_PROC_BROWSER_TEST_F(WebAuthFlowInBrowserTabParamBrowserTest,
                       OnAuthFlowURLChangeCalled) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");

  // Observer for waiting until a navigation to a url has finished.
  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  // The delegate method OnAuthFlowURLChange should be called
  // by DidStartNavigation.
  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  StartWebAuthFlow(auth_url);

  navigation_observer.WaitForNavigationFinished();
}

IN_PROC_BROWSER_TEST_F(WebAuthFlowInBrowserTabParamBrowserTest,
                       OnAuthFlowFailureChangeCalled) {
  // Navigate to a url that doesn't exist.
  const GURL error_url = embedded_test_server()->GetURL("/error");

  content::TestNavigationObserver navigation_observer(error_url);
  navigation_observer.StartWatchingNewWebContents();

  // The delegate method OnAuthFlowFailure should be called
  // by DidFinishNavigation.
  EXPECT_CALL(mock(), OnAuthFlowFailure(WebAuthFlow::LOAD_FAILED));
  StartWebAuthFlow(error_url);

  navigation_observer.WaitForNavigationFinished();
}

// Tests that the flow launched in silent mode with default parameters will
// terminate immediately with the "interacation required" error if the page
// loads and does not navigate to the redirect URL.
IN_PROC_BROWSER_TEST_F(WebAuthFlowInBrowserTabParamBrowserTest,
                       OnAuthFlowFailureCalledInteractionRequired) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");

  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  // The delegate method OnAuthFlowURLChange should be called
  // by DidStartNavigation.
  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  // In SILENT mode, DidStopLoading() will force the auth flow to fail if it has
  // not already redirected, because we did not specify a timeout.
  EXPECT_CALL(mock(), OnAuthFlowFailure(WebAuthFlow::INTERACTION_REQUIRED));
  StartWebAuthFlow(auth_url, WebAuthFlow::SILENT);

  navigation_observer.Wait();
}

// Tests that the flow launched in silent mode with
// `abortOnLoadForNonInteractive` set to `false` will terminate with the
// "interaction required" after a specified timeout if the page loads and does
// not navigate to the redirect URL.
IN_PROC_BROWSER_TEST_F(WebAuthFlowInBrowserTabParamBrowserTest,
                       OnAuthFlowInteractionRequiredWithTimeout) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");

  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  // The delegate method OnAuthFlowURLChange should be called
  // by DidStartNavigation.
  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  // In SILENT mode, DidStopLoading() will wait for our specified 50ms timeout
  // before calling OnAuthFlowFailure.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  StartWebAuthFlow(auth_url, WebAuthFlow::SILENT, /*profile=*/nullptr,
                   WebAuthFlow::AbortOnLoad::kNo,
                   /*timeout_for_non_interactive=*/base::Milliseconds(50));
  navigation_observer.Wait();
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Increment the time by 40ms - nothing should happen.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  timeout_task_runner()->FastForwardBy(base::Milliseconds(40));
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Now we exceed our 50ms limit and expect a failure.
  EXPECT_CALL(mock(), OnAuthFlowFailure(WebAuthFlow::INTERACTION_REQUIRED));
  timeout_task_runner()->FastForwardBy(base::Milliseconds(20));
}

// Tests that the flow launched in silent mode with
// `abortOnLoadForNonInteractive` set to `false` will terminate with the
// "interaction required" error after a default timeout if the page loads and
// does not navigate to the redirect URL.
IN_PROC_BROWSER_TEST_F(WebAuthFlowInBrowserTabParamBrowserTest,
                       OnAuthFlowInteractionRequiredWithDefaultTimeout) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");

  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  // The delegate method OnAuthFlowURLChange should be called
  // by DidStartNavigation.
  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  // In SILENT mode, DidStopLoading() will wait for the default 1 minute timeout
  // before calling OnAuthFlowFailure.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  StartWebAuthFlow(auth_url, WebAuthFlow::SILENT, /*profile=*/nullptr,
                   WebAuthFlow::AbortOnLoad::kNo);
  navigation_observer.Wait();
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Increment the time by 59s - nothing should happen.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  timeout_task_runner()->FastForwardBy(base::Seconds(59));
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Now we exceed the 1 minute default limit and expect a failure.
  // The error is "interaction required" when the flow times out when the page
  // has already loaded.
  EXPECT_CALL(mock(), OnAuthFlowFailure(WebAuthFlow::INTERACTION_REQUIRED));
  timeout_task_runner()->FastForwardBy(base::Seconds(2));
}

// Tests that the flow launched in silent mode with `timeoutMsForNonInteractive`
// set will terminate with the "timed out" error after a timeout if the page
// fails to load (distinct from the flow failing to navigate to the redirect URL
// in time).
IN_PROC_BROWSER_TEST_F(WebAuthFlowInBrowserTabParamBrowserTest,
                       OnAuthFlowPageLoadTimeout) {
  const GURL auth_url = embedded_test_server()->GetURL("/hung-after-headers");

  // The delegate method OnAuthFlowURLChange should be called
  // by DidStartNavigation.
  base::RunLoop run_loop;
  ON_CALL(mock(), OnAuthFlowURLChange(testing::_))
      .WillByDefault([&run_loop](const GURL& url) { run_loop.Quit(); });
  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  // In SILENT mode, DidStopLoading() will wait for our specified 50ms timeout
  // before calling OnAuthFlowFailure.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  StartWebAuthFlow(auth_url, WebAuthFlow::SILENT, /*profile=*/nullptr,
                   WebAuthFlow::AbortOnLoad::kYes,
                   /*timeout_for_non_interactive=*/base::Milliseconds(50));
  // Wait for navigation to the failing page to start first.
  run_loop.Run();
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Increment the time by 40ms - nothing should happen.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  timeout_task_runner()->FastForwardBy(base::Milliseconds(40));
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Now we exceed our 50ms limit and expect a failure. The error is "load
  // timed out" when the flow times out while the page is still loading.
  EXPECT_CALL(mock(), OnAuthFlowFailure(WebAuthFlow::TIMED_OUT));
  timeout_task_runner()->FastForwardBy(base::Milliseconds(20));
}

// Tests that the flow launched in silent mode with
// `abortOnLoadForNonInteractive` set to `false` and
// `timeoutMsForNonInteractive` set will succeed if it navigates to the redirect
// URL before the timeout.
IN_PROC_BROWSER_TEST_F(WebAuthFlowInBrowserTabParamBrowserTest,
                       OnAuthFlowRedirectBeforeTimeout) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");

  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  // The delegate method OnAuthFlowURLChange should be called
  // by DidStartNavigation.
  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  // In SILENT mode, DidStopLoading() will wait for our specified 50ms timeout
  // before calling OnAuthFlowFailure.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  StartWebAuthFlow(auth_url, WebAuthFlow::SILENT, /*profile=*/nullptr,
                   WebAuthFlow::AbortOnLoad::kNo,
                   /*timeout_for_non_interactive=*/base::Milliseconds(50));

  navigation_observer.Wait();
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Increment the time by 40ms - nothing should happen.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  timeout_task_runner()->FastForwardBy(base::Milliseconds(40));
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Redirect after page load and check we get OnAuthFlowURLChange.
  const GURL redirect_url = embedded_test_server()->GetURL("/title2.html");
  EXPECT_CALL(mock(), OnAuthFlowURLChange(redirect_url));
  EXPECT_TRUE(JsRedirectToUrl(redirect_url));
}

// Tests that the loaded auth page can redirect multiple times and fails only
// after the timeout.
IN_PROC_BROWSER_TEST_F(WebAuthFlowInBrowserTabParamBrowserTest,
                       OnAuthFlowMultipleRedirects) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");

  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  // The delegate method OnAuthFlowURLChange should be called
  // by DidStartNavigation.
  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  // In SILENT mode, DidStopLoading() will wait for our specified 50ms timeout
  // before calling OnAuthFlowFailure.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  StartWebAuthFlow(auth_url, WebAuthFlow::SILENT, /*profile=*/nullptr,
                   WebAuthFlow::AbortOnLoad::kNo,
                   /*timeout_for_non_interactive=*/base::Milliseconds(50));

  navigation_observer.Wait();
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Increment the time by 10ms - nothing should happen.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  timeout_task_runner()->FastForwardBy(base::Milliseconds(10));
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Redirect after page load and check we get OnAuthFlowURLChange.
  const GURL redirect_url = embedded_test_server()->GetURL("/title2.html");
  EXPECT_CALL(mock(), OnAuthFlowURLChange(redirect_url));
  EXPECT_TRUE(JsRedirectToUrl(redirect_url));

  // Increment the time by 10ms - nothing should happen.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  timeout_task_runner()->FastForwardBy(base::Milliseconds(10));
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Redirect after 2nd page load and check we get OnAuthFlowURLChange.
  const GURL redirect_url2 = embedded_test_server()->GetURL("/title3.html");
  EXPECT_CALL(mock(), OnAuthFlowURLChange(redirect_url2));
  EXPECT_TRUE(JsRedirectToUrl(redirect_url2));
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Increment the time by 10ms - nothing should happen.
  EXPECT_CALL(mock(), OnAuthFlowFailure).Times(0);
  timeout_task_runner()->FastForwardBy(base::Milliseconds(10));
  testing::Mock::VerifyAndClearExpectations(&mock());

  // Now we exceed our 50ms limit and expect a failure.
  EXPECT_CALL(mock(), OnAuthFlowFailure(WebAuthFlow::INTERACTION_REQUIRED));
  timeout_task_runner()->FastForwardBy(base::Milliseconds(30));
}

class WebAuthFlowInfoBarBrowserTest : public WebAuthFlowBrowserTest,
                                      public testing::WithParamInterface<bool> {
 protected:
  WebAuthFlowInfoBarBrowserTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeatureWithParameters(
          infobars::kCentralizedInfoBarFramework,
          {{infobars::kMigratedWebAuthFlow.name, "true"}});
    } else {
      feature_list_.InitAndDisableFeature(
          infobars::kCentralizedInfoBarFramework);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// This test is in two parts:
// - First create a WebAuthFlow in interactive mode that will create a popup
// window with the auth_url.
// - Close the new created window, simulating the user declining the consent.
//
// These two tests are combined into one in order not to re-test the window
// creation twice.
IN_PROC_BROWSER_TEST_P(WebAuthFlowInfoBarBrowserTest,
                       InteractivePopupWindowCreatedWithAuthURL_ThenCloseTab) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);

  const std::string extension_name = "extension_name";
  web_auth_flow()->SetShouldShowInfoBar(extension_name);

  navigation_observer.WaitForWindow(web_auth_flow());

  BrowserWindowInterface* popup_browser =
      browser_window_util::GetBrowserForTabContents(*web_contents());
  EXPECT_EQ(popup_browser->GetType(), BrowserWindowInterface::TYPE_POPUP);
  EXPECT_NE(GetFirstActivatedBrowser(), popup_browser);
  TabListInterface* tabs = TabListInterface::From(popup_browser);
  EXPECT_EQ(tabs->GetActiveTab()->GetContents()->GetLastCommittedURL(),
            auth_url);

  // Check info bar exists and displays proper message with extension name.
  ConfirmInfoBarDelegate* infobar_delegate = GetInfoBarDelegate();
  ASSERT_TRUE(infobar_delegate);
  EXPECT_EQ(
      infobar_delegate->GetIdentifier(),
      infobars::InfoBarDelegate::EXTENSIONS_WEB_AUTH_FLOW_INFOBAR_DELEGATE);
  EXPECT_NE(infobar_delegate->GetMessageText().find(
                base::UTF8ToUTF16(extension_name)),
            std::u16string::npos);

  //---------------------------------------------------------------------
  // Part of the test that closes the tab, simulating declining the consent.
  //---------------------------------------------------------------------
  EXPECT_CALL(mock(), OnAuthFlowFailure(WebAuthFlow::Failure::WINDOW_CLOSED));
  tabs->GetActiveTab()->Close();
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebAuthFlowInfoBarBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Migrated" : "Legacy";
                         });

IN_PROC_BROWSER_TEST_F(
    WebAuthFlowBrowserTest,
    InteractivePopupWindowCreatedWithAuthURL_NavigationInURLDoesNotBreakTheFlow) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);
  web_auth_flow()->SetShouldShowInfoBar("extension name");

  navigation_observer.WaitForWindow(web_auth_flow());

  //---------------------------------------------------------------------
  // Browser-initiated URL change in the opened tab before completing the auth
  // flow should not trigger an auth flow failure in popup window mode
  // specifically to allow Back/Forward navigation. Other types of URL changes
  // such as new URL input are actually disabled in the Popup window by the UI.
  //---------------------------------------------------------------------
  testing::Mock::VerifyAndClearExpectations(&mock());

  ASSERT_TRUE(GetInfoBarDelegate());

  BrowserWindowInterface* popup_browser =
      browser_window_util::GetBrowserForTabContents(*web_contents());
  EXPECT_EQ(popup_browser->GetType(), BrowserWindowInterface::TYPE_POPUP);
  EXPECT_NE(GetFirstActivatedBrowser(), popup_browser);

  // Simulate an internal navigation, such as an authentication that needs an
  // input of username and password on two different pages/urls.
  GURL new_url = embedded_test_server()->GetURL("/title2.html");
  EXPECT_CALL(mock(), OnAuthFlowURLChange(new_url));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), new_url));

  EXPECT_EQ(web_contents()->GetURL(), new_url);

  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  // TODO(crbug.com/40272465): Need to disable BackForwardCaching as it
  // causes crashes since the WebContent is initially loaded in an
  // unattached mode.
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);
  ASSERT_TRUE(content::HistoryGoBack(web_contents()));

  EXPECT_EQ(web_contents()->GetURL(), auth_url);

  // Popup window is still active.
  EXPECT_TRUE(popup_browser);
  EXPECT_EQ(browser_window_util::GetBrowserForTabContents(*web_contents()),
            popup_browser);

  // Infobar should not be closed on navigation.
  EXPECT_TRUE(GetInfoBarDelegate());
}

// These tests run into Android's background activity launch restrictions.
// Specifically, Chrome for Android is scoped to its Activity and this test
// creates browser windows without an active activity/task.
#if BUILDFLAG(ENABLE_EXTENSIONS)
IN_PROC_BROWSER_TEST_F(
    WebAuthFlowBrowserTest,
    InteractiveNoBrowser_WebAuthCreatesBrowserWithPopupWindow) {
  Profile* profile = GetProfile();
  // Simulates an extension being opened, in order for the profile not to be
  // added for destruction.
  ScopedProfileKeepAlive profile_keep_alive(
      profile, ProfileKeepAliveOrigin::kBackgroundMode);
  // ScopedKeepAlive is not supported on Android as KeepAliveRegistry is not
  // used/linked there. The process lifetime is managed by the OS/test runner.
  ScopedKeepAlive keep_alive{KeepAliveOrigin::BROWSER_TEST,
                             KeepAliveRestartOption::DISABLED};
  CloseBrowserSynchronously(GetFirstActivatedBrowser());
  ASSERT_FALSE(extensions::browser_window_util::GetLastActiveBrowserWithProfile(
      *profile, /*include_incognito_or_parent=*/false));

  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE, profile);

  navigation_observer.WaitForWindow(web_auth_flow());

  BrowserWindowInterface* new_browser =
      extensions::browser_window_util::GetLastActiveBrowserWithProfile(
          *profile, /*include_incognito_or_parent=*/false);
  EXPECT_TRUE(new_browser);
  EXPECT_EQ(new_browser->GetType(), BrowserWindowInterface::TYPE_POPUP);
  EXPECT_EQ(TabListInterface::From(new_browser)
                ->GetActiveTab()
                ->GetContents()
                ->GetLastCommittedURL(),
            auth_url);
}

// This is a regression test for crbug.com/40268316, makes sure the opened popup
// window does not trigger Session restore.
IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest,
                       InteractiveNoBrowser_NotActivatingSessionRestore) {
  Profile* profile = GetProfile();

  // Enable SessionRestore to last used pages.
  SessionStartupPref startup_pref(SessionStartupPref::LAST);
  SessionStartupPref::SetStartupPref(profile, startup_pref);

  // Simulates an extension being opened, with no active browser.
  ScopedProfileKeepAlive profile_keep_alive(
      profile, ProfileKeepAliveOrigin::kBackgroundMode);
  ScopedKeepAlive keep_alive{KeepAliveOrigin::BROWSER_TEST,
                             KeepAliveRestartOption::DISABLED};
  CloseBrowserSynchronously(GetFirstActivatedBrowser());
  ASSERT_FALSE(extensions::browser_window_util::GetLastActiveBrowserWithProfile(
      *profile, /*include_incognito_or_parent*/ false));

  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE, profile);
  navigation_observer.WaitForWindow(web_auth_flow());

  // Makes sure only one browser is created and profile is not trying to restore
  // previous tabs.
  EXPECT_FALSE(SessionRestore::IsRestoring(profile));
  EXPECT_EQ(GetAllBrowserWindowInterfaces().size(), 1u);

  BrowserWindowInterface* new_browser =
      extensions::browser_window_util::GetLastActiveBrowserWithProfile(
          *profile, /*include_incognito_or_parent=*/false);
  EXPECT_TRUE(new_browser);
  EXPECT_EQ(new_browser->GetType(), BrowserWindowInterface::TYPE_POPUP);
  EXPECT_EQ(TabListInterface::From(new_browser)
                ->GetActiveTab()
                ->GetContents()
                ->GetLastCommittedURL(),
            auth_url);
}
#endif

IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest, SilentNewTabNotCreated) {
  Profile* profile = GetProfile();

  TabListInterface* tabs = TabListInterface::From(
      extensions::browser_window_util::GetLastActiveBrowserWithProfile(
          *profile, /*include_incognito_or_parent=*/false));
  int initial_tab_count = tabs->GetTabCount();

  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  EXPECT_CALL(mock(),
              OnAuthFlowFailure(WebAuthFlow::Failure::INTERACTION_REQUIRED));
  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::SILENT);

  navigation_observer.Wait();

  // Tab not created, tab count did not increase.
  EXPECT_EQ(tabs->GetTabCount(), initial_tab_count);
}

IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest,
                       InteractiveNewTabCreatedWithAuthURL_NoInfoBarByDefault) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);

  navigation_observer.WaitForWindow(web_auth_flow());

  BrowserWindowInterface* popup_browser =
      browser_window_util::GetBrowserForTabContents(*web_contents());
  TabListInterface* tabs = TabListInterface::From(popup_browser);
  EXPECT_NE(GetFirstActivatedBrowser(), popup_browser);
  EXPECT_EQ(tabs->GetActiveTab()->GetContents()->GetLastCommittedURL(),
            auth_url);

  // Check info bar is not created if not set via
  // `SetShouldShowInfoBar())`.
  EXPECT_FALSE(GetInfoBarDelegate());
}

IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest,
                       PopupWindowOpened_ThenCloseWindow) {
  size_t initial_browser_count = GetAllBrowserWindowInterfaces().size();

  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);

  navigation_observer.WaitForWindow(web_auth_flow());

  // New popup window is a browser, browser count should increment by 1.
  EXPECT_EQ(GetAllBrowserWindowInterfaces().size(), initial_browser_count + 1);

  // Retrieve the browser used in the WebAuthFlow, the popup window.
  BrowserWindowInterface* popup_window_browser =
      browser_window_util::GetBrowserForTabContents(*web_contents());
  EXPECT_NE(popup_window_browser, GetFirstActivatedBrowser());
  EXPECT_EQ(popup_window_browser->GetType(),
            BrowserWindowInterface::TYPE_POPUP);

  TabListInterface* popup_tabs = TabListInterface::From(popup_window_browser);
  EXPECT_EQ(popup_tabs->GetTabCount(), 1);
  EXPECT_EQ(popup_tabs->GetActiveTab()->GetContents()->GetLastCommittedURL(),
            auth_url);

  //---------------------------------------------------------------------
  // Closing the browser popup window, simulating declining the consent.
  //---------------------------------------------------------------------
  base::test::TestFuture<WebAuthFlow::Failure> future;
  EXPECT_CALL(mock(), OnAuthFlowFailure(WebAuthFlow::Failure::WINDOW_CLOSED))
      .WillOnce([&future](WebAuthFlow::Failure failure) {
        future.SetValue(failure);
      });
#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  CloseBrowserSynchronously(popup_window_browser);
#else
  popup_window_browser->GetWindow()->Close();
#endif
  EXPECT_EQ(future.Get(), WebAuthFlow::Failure::WINDOW_CLOSED);
}

IN_PROC_BROWSER_TEST_F(
    WebAuthFlowBrowserTest,
    Interactive_MarkedForDeletionProfileNotAllowedToCreatePopupWindow) {
  // Marking active profile for deletion.
  MarkProfileDirectoryForDeletion(GetProfile()->GetPath());

  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");

  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  // Profiles marked for deletion are not allowed to create a popup window and
  // should return an error.
  EXPECT_CALL(mock(),
              OnAuthFlowFailure(WebAuthFlow::Failure::CANNOT_CREATE_WINDOW));
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);
  navigation_observer.Wait();
}

IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest, PopupWindowOpened_WithBounds) {
  size_t initial_browser_count = GetAllBrowserWindowInterfaces().size();

  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);

  EXPECT_CALL(mock(), OnAuthFlowURLChange(auth_url));
  const gfx::Rect test_bounds(35, 47, 400, 400);
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE, nullptr,
                   WebAuthFlow::AbortOnLoad::kYes, std::nullopt, test_bounds);

  navigation_observer.WaitForWindow(web_auth_flow());

  // New popup window is a browser, browser count should increment by 1.
  EXPECT_EQ(GetAllBrowserWindowInterfaces().size(), initial_browser_count + 1);

  // Retrieve the browser used in the WebAuthFlow, the popup window.
  BrowserWindowInterface* popup_window_browser =
      browser_window_util::GetBrowserForTabContents(*web_contents());
  ASSERT_TRUE(popup_window_browser);
  EXPECT_NE(popup_window_browser, GetFirstActivatedBrowser());

  if (CanApplyRequestedBounds(popup_window_browser)) {
    gfx::Rect bounds = popup_window_browser->GetWindow()->GetBounds();
    EXPECT_NEAR(bounds.x(), test_bounds.x(), kBoundsToleranceDip);
    EXPECT_NEAR(bounds.y(), test_bounds.y(), kBoundsToleranceDip);
    // The final width and height can contain platform-specific offsets for the
    // window title bar, which we don't want to assert exactly here.
    EXPECT_GE(bounds.width(), test_bounds.width() - kBoundsToleranceDip);
    EXPECT_GE(bounds.height(), test_bounds.height() - kBoundsToleranceDip);
  }
}

IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest,
                       WebContentsDestroyedBeforeProfileShutDown) {
  // Default mock implementation of OnAuthFlowFailure deletes the flow. We do
  // not want that behavior in this test because we want to verify WebAuthFlow's
  // internal state before destruction.
  ON_CALL(mock(), OnAuthFlowFailure)
      .WillByDefault([](WebAuthFlow::Failure failure) {});

  size_t initial_browser_count = GetAllBrowserWindowInterfaces().size();

  // Start a WebAuthFlow that will create a popup window.
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);
  navigation_observer.WaitForWindow(web_auth_flow());

  // Authentication flow should have created a popup window.
  EXPECT_EQ(GetAllBrowserWindowInterfaces().size(), initial_browser_count + 1);

  BrowserWindowInterface* popup =
      browser_window_util::GetBrowserForTabContents(*web_contents());

  // Simulate profile destruction notification and wait for the auth popup to
  // close.
  {
    BrowserEventWaiter waiter(BrowserEventWaiter::Event::CLOSED, popup);
    static_cast<ProfileObserver*>(web_auth_flow())
        ->OnProfileWillBeDestroyed(GetProfile());
  }

  // Verify that WebAuthFlow closed the WebContents.
  EXPECT_TRUE(web_auth_flow());
  EXPECT_FALSE(web_auth_flow()->web_contents());
  EXPECT_EQ(GetAllBrowserWindowInterfaces().size(), initial_browser_count);
}

IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest, StartAfterShutdownStarted) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  EXPECT_CHECK_DEATH({
    GetProfile()->NotifyWillBeDestroyed();
    ASSERT_TRUE(GetProfile()->ShutdownStarted());
    StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);
  });
}

// The navigation must be attributed to the origin that supplied the URL, so
// that it is not treated as a trusted browser-initiated navigation. See
// https://crbug.com/523264945.
IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest, InitiatorOriginPropagated) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  const url::Origin initiator_origin = url::Origin::Create(
      GURL("chrome-extension://abcdefghijklmnopabcdefghijklmnop/"));

  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE,
                   /*profile=*/nullptr, WebAuthFlow::AbortOnLoad::kYes,
                   /*timeout_for_non_interactive=*/std::nullopt,
                   /*popup_bounds=*/std::nullopt, initiator_origin);
  navigation_observer.WaitForWindow(web_auth_flow());

  EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  EXPECT_EQ(initiator_origin, navigation_observer.last_initiator_origin());
}

// Flows that don't pass an initiator origin (i.e. the Gaia remote consent
// flow) keep navigating as browser-initiated.
IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest, NoInitiatorOriginByDefault) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");

  WebAuthFlowTestNavigationObserver navigation_observer(auth_url);
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);
  navigation_observer.WaitForWindow(web_auth_flow());

  EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  EXPECT_EQ(std::nullopt, navigation_observer.last_initiator_origin());
}

#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest,
                       PopupCreationFailure_CallsCannotCreateWindow) {
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);

  base::test::TestFuture<WebAuthFlow::Failure> future;
  EXPECT_CALL(mock(),
              OnAuthFlowFailure(WebAuthFlow::Failure::CANNOT_CREATE_WINDOW))
      .WillOnce([&future](WebAuthFlow::Failure failure) {
        future.SetValue(failure);
      });

  web_auth_flow()->OnBrowserWindowInterfaceInitialized(nullptr);
  EXPECT_EQ(future.Get(), WebAuthFlow::Failure::CANNOT_CREATE_WINDOW);
}

IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest,
                       JavaStartActivityFails_ReportsCannotCreateWindow) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_PopupCreatorImpl_setTryStartActivityResultForTesting(env, false);

  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");

  base::test::TestFuture<WebAuthFlow::Failure> future;
  EXPECT_CALL(mock(),
              OnAuthFlowFailure(WebAuthFlow::Failure::CANNOT_CREATE_WINDOW))
      .WillOnce([this, &future](WebAuthFlow::Failure failure) {
        // Delete the flow synchronously, as real delegates do.
        DeleteWebAuthFlow();
        future.SetValue(failure);
      });

  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);
  EXPECT_EQ(future.Get(), WebAuthFlow::Failure::CANNOT_CREATE_WINDOW);
}

namespace {
// Runs `callback` on the first DidStopLoading. Registered after WebAuthFlow,
// so it runs after WebAuthFlow::AfterUrlLoaded() has posted the deferred
// popup launch.
class StopLoadingObserver : public content::WebContentsObserver {
 public:
  StopLoadingObserver(content::WebContents* web_contents,
                      base::OnceClosure callback)
      : content::WebContentsObserver(web_contents),
        callback_(std::move(callback)) {}

  void DidStopLoading() override {
    if (callback_) {
      std::move(callback_).Run();
    }
  }

 private:
  base::OnceClosure callback_;
};
}  // namespace

// The delegate detaches (e.g. the redirect URL was reached) after the popup
// launch was posted but before it ran. The launch must be abandoned and the
// WebContents destroyed, not handed to an ownerless popup.
IN_PROC_BROWSER_TEST_F(WebAuthFlowBrowserTest,
                       Interactive_DelegateDetachedBeforeLaunch_NoPopup) {
  size_t initial_browser_count = GetAllBrowserWindowInterfaces().size();
  const GURL auth_url = embedded_test_server()->GetURL("/title1.html");
  EXPECT_CALL(mock(), OnAuthFlowFailure(testing::_)).Times(0);

  StartWebAuthFlow(auth_url, WebAuthFlow::Mode::INTERACTIVE);
  content::WebContents* contents = web_contents();
  ASSERT_TRUE(contents);
  content::WebContentsDestroyedWatcher destroyed_watcher(contents);
  StopLoadingObserver detach_on_stop(
      contents, base::BindOnce(&WebAuthFlowBrowserTest::DeleteWebAuthFlow,
                               base::Unretained(this)));

  destroyed_watcher.Wait();
  EXPECT_TRUE(destroyed_watcher.IsDestroyed());
  EXPECT_EQ(GetAllBrowserWindowInterfaces().size(), initial_browser_count);
}
#endif

}  //  namespace extensions
