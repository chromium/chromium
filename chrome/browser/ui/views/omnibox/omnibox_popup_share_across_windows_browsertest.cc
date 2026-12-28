// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_webui_creation.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_content_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_location_bar_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_spare_test_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_client.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_factory.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_pool_host.h"
#include "chrome/browser/ui/views/omnibox/test_omnibox_popup_webui_pool_host.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/memory_coordinator_browsertest_util.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

// Returns the input of the last result that the classic popup page received.
constexpr char kPageResultInputScript[] = R"(
  (() => {
    const result = document.querySelector('omnibox-popup-app').result_;
    return result ? result.input : '';
  })();
)";

// Marks the app element of a popup page, and tells whether the page has an
// app element without the mark.
constexpr char kMarkAppElementScript[] =
    "document.querySelector('omnibox-popup-app, omnibox-full-app').marked = "
    "true;";
constexpr char kHasUnmarkedAppElementScript[] = R"(
  (() => {
    const app = document.querySelector('omnibox-popup-app, omnibox-full-app');
    return !!app && !app.marked;
  })();
)";

}  // namespace

// Tests that browser windows of a profile share the classic WebUI popup with
// `omnibox::kOmniboxWebUIPopupShareAcrossWindows`.
class OmniboxPopupShareAcrossWindowsBrowserTest : public InProcessBrowserTest {
 public:
  OmniboxPopupShareAcrossWindowsBrowserTest() {
    feature_list_.InitWithFeatures(
        {omnibox::internal::kWebUIOmniboxPopup,
         omnibox::kOmniboxWebUIPopupShareAcrossWindows,
         omnibox::kOmniboxKeepOpenOnFileSelection},
        {features::kWebUILocationBar});
  }

 protected:
  static LocationBar* GetLocationBar(BrowserWindowInterface* browser) {
    return BrowserView::GetBrowserViewForBrowser(browser)->GetLocationBar();
  }

  static OmniboxPopupHost* GetPopupHost(BrowserWindowInterface* browser) {
    return GetLocationBar(browser)->GetOmniboxPopupView()->popup_host();
  }

  // For presenter-only state.
  static OmniboxPopupPresenterBase* GetPresenter(
      BrowserWindowInterface* browser) {
    BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
    if (LocationBarView* view = browser_view->toolbar()->location_bar_view()) {
      return view->GetOmniboxPopupPresenterForTesting();
    }
    return static_cast<WebUILocationBar*>(browser_view->GetLocationBar())
        ->GetOmniboxPopupPresenterForTesting();
  }

  // Runs an omnibox query in `browser` whose synchronous matches open the
  // suggestion popup.
  static void StartAutocomplete(BrowserWindowInterface* browser,
                                const std::u16string& text) {
    // Leaves nothing focused, so that the window deactivation that follows
    // `CreateBrowser()` on some platforms cannot blur the omnibox and close
    // the popup.
    BrowserView::GetBrowserViewForBrowser(browser)
        ->GetFocusManager()
        ->SetFocusedView(nullptr);
    OmniboxController* controller =
        GetLocationBar(browser)->GetOmniboxController();
    controller->edit_model()->SetUserText(text);
    AutocompleteInput input(
        text, metrics::OmniboxEventProto::BLANK,
        ChromeAutocompleteSchemeClassifier(browser->GetProfile()));
    input.set_omit_asynchronous_matches(true);
    controller->StartAutocomplete(input);
  }

  static void ClosePopup(BrowserWindowInterface* browser) {
    GetLocationBar(browser)->GetOmniboxController()->StopAutocomplete(
        /*clear_result=*/true);
  }

  static content::WebContents* GetPopupContents(
      BrowserWindowInterface* browser) {
    OmniboxPopupWebUIBaseContent* content =
        GetPopupHost(browser)->GetWebUIContent();
    return content ? content->GetWrappedWebContents() : nullptr;
  }

  // Waits until the popup page in `contents` has loaded and its handlers are
  // ready.
  static void WaitForPopupPage(content::WebContents* contents) {
    CHECK(content::WaitForLoadStop(contents));
    OmniboxPopupUI* popup_ui =
        contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
    CHECK(base::test::RunUntil([&]() {
      return popup_ui->omnibox_handler() && popup_ui->is_popup_handler_ready();
    }));
  }

  // Opens the suggestion popup of `browser` and waits until its page has
  // bound its handlers. Returns the popup's WebContents.
  static content::WebContents* OpenLoadedPopup(
      BrowserWindowInterface* browser) {
    StartAutocomplete(browser, u"foo");
    content::WebContents* contents = GetPopupContents(browser);
    CHECK(contents);
    WaitForPopupPage(contents);
    return contents;
  }

  // Runs the tasks posted so far.
  static void FlushPostedTasks() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Opens another window of the profile and waits until the window manager
  // has activated it. Window managers that activate a new window
  // asynchronously, e.g. Mutter on Wayland, would otherwise deactivate the
  // other windows later in the test, closing their popups, or override the
  // test's own `ActivateBrowser()` calls, which makes the new window take idle
  // popups.
  BrowserWindowInterface* CreateActiveBrowser() {
    BrowserWindowInterface* new_browser =
        CreateBrowser(browser()->GetProfile());
    ui_test_utils::WaitUntilBrowserBecomeActive(new_browser);
    return new_browser;
  }

  // Notifies the browser window's observers that it became active. Some
  // window managers (e.g. Mutter on Wayland) ignore programmatic activation.
  static void ActivateBrowser(BrowserWindowInterface* browser) {
    BrowserView::GetBrowserViewForBrowser(browser)
        ->GetWidget()
        ->OnNativeWidgetActivationChanged(/*active=*/true);
  }

  static std::string GetPageResultInput(content::WebContents* contents) {
    return content::EvalJs(contents, kPageResultInputScript).ExtractString();
  }

  static OmniboxPopupWebUIPool* GetPool(Profile* profile) {
    return OmniboxPopupWebUIPoolFactory::GetForProfile(profile);
  }

  // Destroys any attached classic popup on `browser` so multi-window tests
  // start with a deterministic empty host.
  static void ClearPopupContent(BrowserWindowInterface* browser) {
    if (GetPresenter(browser)->GetWebUIContent()) {
      ClosePopup(browser);
      GetPresenter(browser)->Hide();
      // Destroys the released WebContents.
      GetPresenter(browser)->ReleaseWebUIContents();
    }
  }

  // Holds the popup on `browser` busy via a deactivation blocker and opens it
  // loaded and shown. Sets `*out` (when non-null) to its `WebContents`.
  [[nodiscard]] static std::unique_ptr<OmniboxPopupDeactivationBlocker>
  OpenBusyPopup(BrowserWindowInterface* browser,
                content::WebContents** out = nullptr) {
    // Hold the blocker before opening so focus loss from parallel test
    // processes on the shared display cannot close the popup before it finishes
    // loading.
    std::unique_ptr<OmniboxPopupDeactivationBlocker> blocker =
        GetPresenter(browser)->CreateDeactivationBlocker();
    CHECK(blocker);
    content::WebContents* contents = OpenLoadedPopup(browser);
    CHECK(GetPopupHost(browser)->IsShown());
    if (out) {
      *out = contents;
    }
    return blocker;
  }

  struct BusyWithSpare {
    std::unique_ptr<OmniboxPopupDeactivationBlocker> busy_blocker;
    base::WeakPtr<content::WebContents> busy_contents;
    base::WeakPtr<content::WebContents> spare;
  };

  // Clears every window in `empty`, opens a busy loaded classic popup on
  // `busy`, and waits for the resulting loaded detached spare.
  static void SetUpBusyWindowWithSpare(
      BrowserWindowInterface* busy,
      std::vector<BrowserWindowInterface*> empty,
      BusyWithSpare& out) {
    for (BrowserWindowInterface* window : empty) {
      ClearPopupContent(window);
    }
    content::WebContents* busy_contents = nullptr;
    out.busy_blocker = OpenBusyPopup(busy, &busy_contents);
    ASSERT_TRUE(busy_contents);
    out.busy_contents = busy_contents->GetWeakPtr();
    content::WebContents* spare =
        WaitForLoadedSpare(GetPool(busy->GetProfile()),
                           OmniboxPopupState::kClassic, busy_contents);
    ASSERT_TRUE(spare);
    out.spare = spare->GetWeakPtr();
  }

  // Opens a second window without taking `browser()`'s idle classic popup,
  // keeps a separate-profile window active so closing `browser()` cannot bounce
  // activation onto the second window, and closes `browser()`. Returns the
  // second window.
  BrowserWindowInterface* CloseIdleHolderWithSecondWindowOpen() {
    CHECK(GetPresenter(browser())->CanReleaseWebUIContents());

    base::ScopedClosureRunner blocker =
        GetPresenter(browser())->BlockReleaseForTesting();
    BrowserWindowInterface* other_browser = CreateActiveBrowser();
    FlushPostedTasks();
    CHECK(!GetPopupContents(other_browser));
    // Keep a separate-profile window active so closing inactive `browser()`
    // cannot trigger an X11/Wayland activation bounce on `other_browser` that
    // adopts the parked popup before the test inspects it.
    BrowserWindowInterface* active_incognito = CreateIncognitoBrowser();
    ui_test_utils::WaitUntilBrowserBecomeActive(active_incognito);
    FlushPostedTasks();
    blocker.RunAndReset();

    CloseBrowserSynchronously(browser());
    return other_browser;
  }

  // Opens a loaded idle classic popup in `browser()` and closes `browser()`
  // with a second empty window open. Returns the second window and sets
  // `*original_contents` to the closed window's popup `WebContents` (which is
  // still alive iff parked).
  BrowserWindowInterface* CloseHolderWithSecondWindowOpen(
      base::WeakPtr<content::WebContents>* original_contents) {
    content::WebContents* contents = OpenLoadedPopup(browser());
    ClosePopup(browser());
    *original_contents = contents->GetWeakPtr();
    return CloseIdleHolderWithSecondWindowOpen();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Showing the popup in a second window moves the idle popup of the first
// window there instead of loading a new page.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       ShowTakesIdlePopupFromOtherWindow) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  StartAutocomplete(other_browser, u"bar");

  EXPECT_TRUE(GetPopupHost(other_browser)->IsShown());
  EXPECT_EQ(GetPopupContents(other_browser), contents);
  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(contents) == "bar"; }));
}

// A popup that is shown stays in its window; the other window creates its
// own.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       DoesNotTakeShownPopup) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  content::WebContents* contents = OpenLoadedPopup(browser());
  ASSERT_TRUE(GetPopupHost(browser())->IsShown());

  StartAutocomplete(other_browser, u"bar");

  EXPECT_EQ(GetPopupContents(browser()), contents);
  content::WebContents* other_contents = GetPopupContents(other_browser);
  ASSERT_TRUE(other_contents);
  EXPECT_NE(other_contents, contents);
}

// A popup that holds a deactivation blocker, e.g. for an open file dialog,
// stays in its window.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       DoesNotTakePopupWithDeactivationBlocker) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  std::unique_ptr<OmniboxPopupDeactivationBlocker> blocker =
      GetPopupHost(browser())->CreateDeactivationBlocker();
  ASSERT_TRUE(blocker);
  EXPECT_FALSE(GetPresenter(browser())->CanReleaseWebUIContents());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  StartAutocomplete(other_browser, u"bar");

  EXPECT_EQ(GetPopupContents(browser()), contents);
  EXPECT_NE(GetPopupContents(other_browser), contents);
}

// Windows of different profiles never share a popup.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       DoesNotShareAcrossProfiles) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ui_test_utils::WaitUntilBrowserBecomeActive(incognito_browser);

  StartAutocomplete(incognito_browser, u"bar");

  EXPECT_EQ(GetPopupContents(browser()), contents);
  content::WebContents* incognito_contents =
      GetPopupContents(incognito_browser);
  ASSERT_TRUE(incognito_contents);
  EXPECT_NE(incognito_contents, contents);
}

// The window that gave its popup away takes it back when it needs it again.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       PopupMovesBack) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  StartAutocomplete(other_browser, u"bar");
  ClosePopup(other_browser);

  StartAutocomplete(browser(), u"baz");

  EXPECT_EQ(GetPopupContents(browser()), contents);
  EXPECT_FALSE(GetPopupHost(other_browser)->GetWebUIContent());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(contents) == "baz"; }));
}

// The page of a popup that moved to another window replaces its app element
// with one that uses the handlers for the new window.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       MovedPageRebuildsItsApp) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ASSERT_TRUE(content::ExecJs(contents, kMarkAppElementScript));
  ClosePopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  StartAutocomplete(other_browser, u"bar");

  ASSERT_EQ(GetPopupContents(other_browser), contents);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(contents, kHasUnmarkedAppElementScript)
        .ExtractBool();
  }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(contents) == "bar"; }));
  // The rebuilt app and its contextual entrypoint use the new searchbox and
  // popup handlers.
  EXPECT_FALSE(content::EvalJs(contents, R"(
    (async () => {
      const app = document.querySelector('omnibox-popup-app');
      const {metricSource} =
          await app.searchboxBrowserProxy_.handler.getPageClassification();
      return metricSource;
    })();
  )")
                   .ExtractString()
                   .empty());
  EXPECT_TRUE(content::EvalJs(contents, R"(
    (async () => {
      const app = document.querySelector('omnibox-popup-app');
      await app.updateComplete;
      const entrypoint = app.shadowRoot.querySelector(
          'omnibox-popup-contextual-entrypoint');
      const {hint} = await entrypoint.browserProxy_.handler.requestAimHint();
      return typeof hint === 'string';
    })();
  )")
                  .ExtractBool());
}

// Closing the window that holds the shared popup leaves the other windows
// working, whether the next window adopts a parked popup or creates a new one.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       ClosingHolderWindowLeavesOtherWindowWorking) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  StartAutocomplete(other_browser, u"bar");
  ClosePopup(other_browser);
  ASSERT_EQ(GetPopupContents(other_browser), contents);

  CloseBrowserSynchronously(other_browser);
  StartAutocomplete(browser(), u"baz");

  content::WebContents* new_contents = GetPopupContents(browser());
  ASSERT_TRUE(new_contents);
  WaitForPopupPage(new_contents);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(new_contents) == "baz"; }));
}

// Hiding a popup destroys the idle copy that another window created while
// that popup was busy, and keeps a copy that is still shown.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       HidingPopupDropsOtherIdleCopies) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  content::WebContents* contents = OpenLoadedPopup(browser());
  content::WebContents* other_contents = OpenLoadedPopup(other_browser);
  ASSERT_NE(other_contents, contents);

  // The first window's popup is still shown, so it stays.
  ClosePopup(other_browser);
  FlushPostedTasks();
  EXPECT_EQ(GetPopupContents(browser()), contents);
  EXPECT_EQ(GetPopupContents(other_browser), other_contents);

  // Now the other window's copy is idle and goes away.
  ClosePopup(browser());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !GetPopupHost(other_browser)->GetWebUIContent(); }));
  EXPECT_EQ(GetPopupContents(browser()), contents);
}

// A window that becomes active takes the idle popup of another window, so
// that the popup is in place before the user types.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       ActivationTakesIdlePopup) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  ActivateBrowser(other_browser);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(other_browser) == contents; }));
  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());

  ActivateBrowser(browser());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(browser()) == contents; }));
  EXPECT_FALSE(GetPopupHost(other_browser)->GetWebUIContent());
}

// A window that becomes active leaves a popup that is not idle where it is.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       ActivationLeavesBusyPopup) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  std::unique_ptr<OmniboxPopupDeactivationBlocker> blocker =
      GetPopupHost(browser())->CreateDeactivationBlocker();
  ASSERT_TRUE(blocker);
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  ActivateBrowser(other_browser);
  // Runs after the task that the activation posted.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(GetPopupContents(browser()), contents);
  EXPECT_FALSE(GetPopupHost(other_browser)->GetWebUIContent());
}

// A popup whose page is still loading stays in its window.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       DoesNotTakeLoadingPopup) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  StartAutocomplete(browser(), u"foo");
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  ClosePopup(browser());
  ASSERT_TRUE(contents->IsLoading());

  StartAutocomplete(other_browser, u"bar");

  EXPECT_EQ(GetPopupContents(browser()), contents);
  EXPECT_NE(GetPopupContents(other_browser), contents);
}

// A popup whose renderer crashed stays in its window; the other window loads a
// new page.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       DoesNotTakeCrashedPopup) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  content::CrashTab(contents);
  ASSERT_TRUE(contents->IsCrashed());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  StartAutocomplete(other_browser, u"bar");

  EXPECT_EQ(GetPopupContents(browser()), contents);
  content::WebContents* other_contents = GetPopupContents(other_browser);
  ASSERT_TRUE(other_contents);
  EXPECT_NE(other_contents, contents);
}

// Closing the last window of an incognito profile destroys its pool cleanly,
// and the regular profile keeps sharing.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       IncognitoPoolGoesAwayWithItsWindows) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ui_test_utils::WaitUntilBrowserBecomeActive(incognito_browser);
  OpenLoadedPopup(incognito_browser);
  ClosePopup(incognito_browser);
  CloseBrowserSynchronously(incognito_browser);

  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  StartAutocomplete(other_browser, u"bar");
  EXPECT_EQ(GetPopupContents(other_browser), contents);
}

// Tests sharing with the WebUI location bar, which builds its own presenters.
class OmniboxPopupShareAcrossWindowsWebUILocationBarBrowserTest
    : public OmniboxPopupShareAcrossWindowsBrowserTest {
 public:
  OmniboxPopupShareAcrossWindowsWebUILocationBarBrowserTest() {
    location_bar_feature_list_.InitAndEnableFeature(
        features::kWebUILocationBar);
  }

 private:
  base::test::ScopedFeatureList location_bar_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    OmniboxPopupShareAcrossWindowsWebUILocationBarBrowserTest,
    ShowTakesIdlePopupFromOtherWindow) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  StartAutocomplete(other_browser, u"bar");

  EXPECT_EQ(GetPopupContents(other_browser), contents);
  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(contents) == "bar"; }));
}

// Tests sharing when windows prewarm their popup, as in
// production.
class OmniboxPopupShareAcrossWindowsEagerBrowserTest
    : public OmniboxPopupShareAcrossWindowsBrowserTest {
 public:
  OmniboxPopupShareAcrossWindowsEagerBrowserTest()
      : create_popup_webui_on_demand_(
            omnibox::SetCreatePopupWebUIOnDemandForTesting(false)) {
    feature_list_.InitAndDisableFeature(
        omnibox::kOmniboxWebUIPopupDeferCreation);
  }

 private:
  base::AutoReset<bool> create_popup_webui_on_demand_;
  base::test::ScopedFeatureList feature_list_;
};

// A new window skips prewarming its popup when another window of the profile
// already has one, and takes that popup when it first needs it.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsEagerBrowserTest,
                       SkipsPrewarm) {
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  WaitForPopupPage(contents);

  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  // The new window may already have taken the popup on activation, but it
  // never creates its own.
  content::WebContents* other_contents = GetPopupContents(other_browser);
  EXPECT_TRUE(!other_contents || other_contents == contents);

  StartAutocomplete(other_browser, u"bar");

  EXPECT_EQ(GetPopupContents(other_browser), contents);
  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());
}

// Restoring several windows prewarms one popup, not one per window.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsEagerBrowserTest,
                       SeveralWindowsPrewarmOnePopup) {
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  BrowserWindowInterface* second_browser = CreateActiveBrowser();
  BrowserWindowInterface* third_browser = CreateActiveBrowser();

  // A window that becomes active may take the first window's popup, but no
  // window creates its own.
  for (BrowserWindowInterface* window :
       {browser(), second_browser, third_browser}) {
    content::WebContents* window_contents = GetPopupContents(window);
    EXPECT_TRUE(!window_contents || window_contents == contents);
  }
}

// Tests sharing when windows prewarm their popup after their first frame.
class OmniboxPopupShareAcrossWindowsDeferredBrowserTest
    : public OmniboxPopupShareAcrossWindowsBrowserTest {
 public:
  OmniboxPopupShareAcrossWindowsDeferredBrowserTest()
      : create_popup_webui_on_demand_(
            omnibox::SetCreatePopupWebUIOnDemandForTesting(false)) {
    defer_feature_list_.InitAndEnableFeature(
        omnibox::kOmniboxWebUIPopupDeferCreation);
  }

 private:
  base::AutoReset<bool> create_popup_webui_on_demand_;
  base::test::ScopedFeatureList defer_feature_list_;
};

// A window skips prewarming after its first frame when another window of the
// profile already has a popup.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsDeferredBrowserTest,
                       SkipsPrewarmAfterFirstFrame) {
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(browser()) != nullptr; }));
  content::WebContents* contents = GetPopupContents(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  GetPresenter(other_browser)->OnBrowserWindowPresented();
  // Runs after the creation task that the call above posts.
  FlushPostedTasks();

  // The new window may have taken the first window's popup when it became
  // active, but it doesn't create its own.
  content::WebContents* other_contents = GetPopupContents(other_browser);
  EXPECT_TRUE(!other_contents || other_contents == contents);
}

// Tests that windows do not share popups with the feature disabled.
class OmniboxPopupShareAcrossWindowsDisabledBrowserTest
    : public OmniboxPopupShareAcrossWindowsBrowserTest {
 public:
  OmniboxPopupShareAcrossWindowsDisabledBrowserTest() {
    disabled_feature_list_.InitAndDisableFeature(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows);
  }

 private:
  base::test::ScopedFeatureList disabled_feature_list_;
};

// Each window creates its own popup and keeps it.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsDisabledBrowserTest,
                       EachWindowCreatesItsOwnPopup) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  StartAutocomplete(other_browser, u"bar");

  EXPECT_EQ(GetPopupContents(browser()), contents);
  content::WebContents* other_contents = GetPopupContents(other_browser);
  ASSERT_TRUE(other_contents);
  EXPECT_NE(other_contents, contents);
}

// Dropping the idle popups, as memory pressure does, destroys an idle popup
// in an inactive window and keeps a shown one.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       DropIdlePopupsKeepsShownPopup) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  content::WebContents* contents = OpenLoadedPopup(browser());
  OpenLoadedPopup(other_browser);
  ClosePopup(other_browser);
  ActivateBrowser(browser());
  FlushPostedTasks();
  ASSERT_TRUE(GetPresenter(other_browser)->CanReleaseWebUIContents());

  const size_t dropped =
      OmniboxPopupWebUIPoolFactory::GetForProfile(browser()->GetProfile())
          ->DropIdleWebUIContents();

  EXPECT_EQ(dropped, 1u);
  EXPECT_FALSE(GetPopupHost(other_browser)->GetWebUIContent());
  EXPECT_EQ(GetPopupContents(browser()), contents);
}

// Tests dropping idle popups under memory pressure with a timeout for the
// popup of the window that was activated last.
class OmniboxPopupShareAcrossWindowsIdleTimeoutBrowserTest
    : public OmniboxPopupShareAcrossWindowsBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  OmniboxPopupShareAcrossWindowsIdleTimeoutBrowserTest() {
    timeout_feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows,
        {{omnibox::kOmniboxWebUIPopupShareActiveWindowPopupIdleTimeout.name,
          KeepsActiveWindowPopup() ? "inf" : "0s"}});
  }

 protected:
  bool KeepsActiveWindowPopup() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList timeout_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxPopupShareAcrossWindowsIdleTimeoutBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "NoTimeout" : "ZeroTimeout";
                         });

// Without a timeout, dropping the idle popups keeps the idle classic popup of
// the window that was activated last. With one that has passed, it drops it.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareAcrossWindowsIdleTimeoutBrowserTest,
                       DropIdlePopupsActiveWindowPopup) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  ActivateBrowser(browser());
  FlushPostedTasks();
  ASSERT_EQ(GetPopupContents(browser()), contents);
  ASSERT_TRUE(GetPresenter(browser())->CanReleaseWebUIContents());

  EXPECT_EQ(OmniboxPopupWebUIPoolFactory::GetForProfile(browser()->GetProfile())
                ->DropIdleWebUIContents(),
            KeepsActiveWindowPopup() ? 0u : 1u);

  EXPECT_EQ(GetPopupContents(browser()),
            KeepsActiveWindowPopup() ? contents : nullptr);
}

// Tests dropping idle popups under memory pressure with a timeout that the
// popup of the window that was activated last has not passed yet.
class OmniboxPopupShareAcrossWindowsPendingIdleTimeoutBrowserTest
    : public OmniboxPopupShareAcrossWindowsBrowserTest {
 public:
  OmniboxPopupShareAcrossWindowsPendingIdleTimeoutBrowserTest() {
    timeout_feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows,
        {{omnibox::kOmniboxWebUIPopupShareActiveWindowPopupIdleTimeout.name,
          "1h"}});
  }

 private:
  base::test::ScopedFeatureList timeout_feature_list_;
};

// Dropping the idle popups keeps the classic popup of the window that was
// activated last until it has been hidden for the timeout.
IN_PROC_BROWSER_TEST_F(
    OmniboxPopupShareAcrossWindowsPendingIdleTimeoutBrowserTest,
    DropIdlePopupsKeepsActiveWindowPopupUntilTimeout) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  OmniboxPopupUI* popup_ui =
      contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
  ASSERT_FALSE(popup_ui->last_hidden_time().is_null());
  ActivateBrowser(browser());
  FlushPostedTasks();
  ASSERT_EQ(GetPopupContents(browser()), contents);
  ASSERT_TRUE(GetPresenter(browser())->CanReleaseWebUIContents());
  OmniboxPopupWebUIPool* pool =
      OmniboxPopupWebUIPoolFactory::GetForProfile(browser()->GetProfile());

  pool->DropIdleWebUIContents();

  ASSERT_EQ(GetPopupContents(browser()), contents);

  // Moves the time the popup was hidden past the timeout.
  popup_ui->set_last_hidden_time(popup_ui->last_hidden_time() - base::Hours(2));
  pool->DropIdleWebUIContents();

  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());
}

// Tests hiding a classic popup whose show is deferred until visual state is
// ready.
class OmniboxPopupShareAcrossWindowsDeferredShowBrowserTest
    : public OmniboxPopupShareAcrossWindowsPendingIdleTimeoutBrowserTest {
 public:
  OmniboxPopupShareAcrossWindowsDeferredShowBrowserTest() {
    defer_show_feature_list_.InitAndEnableFeature(
        omnibox::kOmniboxWebUIDeferShowUntilVisualStateReady);
  }

 private:
  base::test::ScopedFeatureList defer_show_feature_list_;
};

// Hiding a popup while its show is still deferred records its hide time so
// memory pressure keeps it until the idle timeout passes.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsDeferredShowBrowserTest,
                       HidingDeferredShowRecordsHideTime) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  OmniboxPopupUI* popup_ui =
      contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
  popup_ui->set_last_hidden_time(base::TimeTicks());
  ASSERT_TRUE(popup_ui->last_hidden_time().is_null());

  // `Show()` posts the visual-state callback and keeps the widget hidden until
  // it runs, so closing immediately hides a deferred show.
  StartAutocomplete(browser(), u"bar");
  ASSERT_TRUE(GetPresenter(browser())->IsShown());
  ASSERT_TRUE(GetPresenter(browser())->GetWidget());
  ASSERT_FALSE(GetPresenter(browser())->GetWidget()->IsVisible());
  ClosePopup(browser());

  EXPECT_FALSE(popup_ui->last_hidden_time().is_null());
  ActivateBrowser(browser());
  FlushPostedTasks();
  OmniboxPopupWebUIPoolFactory::GetForProfile(browser()->GetProfile())
      ->DropIdleWebUIContents();
  EXPECT_EQ(GetPopupContents(browser()), contents);
}

// Records where each window's classic popup came from and how long a move
// took.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       RecordsContentSourceAndMoveDuration) {
  base::HistogramTester histograms;
  OpenLoadedPopup(browser());
  ClosePopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  StartAutocomplete(other_browser, u"bar");

  constexpr char kSource[] = "Omnibox.Popup.WebUI.Shared.ContentSource";
  histograms.ExpectBucketCount(
      kSource, OmniboxPopupWebUIPoolClient::ContentSource::kCreated, 1);
  // The new window takes the popup on activation or when it shows it.
  EXPECT_EQ(
      histograms.GetBucketCount(
          kSource, OmniboxPopupWebUIPoolClient::ContentSource::kTakenOnDemand) +
          histograms.GetBucketCount(
              kSource,
              OmniboxPopupWebUIPoolClient::ContentSource::kTakenOnActivation),
      1);
  histograms.ExpectTotalCount("Omnibox.Popup.WebUI.Shared.MoveDuration", 1);
}

// A popup created while another window's popup is busy is recorded as such.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       RecordsCreatedWhileOtherBusy) {
  OpenLoadedPopup(browser());
  ClosePopup(browser());
  // Keeps the first window's popup busy.
  std::unique_ptr<OmniboxPopupDeactivationBlocker> blocker =
      GetPresenter(browser())->CreateDeactivationBlocker();
  ASSERT_TRUE(blocker);
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  // Drop any detached spare preloaded while `browser()`'s popup is blocked so
  // `other_browser` creates a new popup instead of adopting a spare.
  OmniboxPopupWebUIPoolFactory::GetForProfile(browser()->GetProfile())
      ->DropIdleWebUIContents();
  ASSERT_FALSE(GetPresenter(other_browser)->GetWebUIContent());
  base::HistogramTester histograms;

  // Creates the content without showing it, since only its source matters.
  ASSERT_TRUE(GetPresenter(other_browser)
                  ->GetOrCreateWebUIContent(
                      OmniboxPopupPresenterBase::CreationReason::kShow));

  constexpr char kSource[] = "Omnibox.Popup.WebUI.Shared.ContentSource";
  histograms.ExpectBucketCount(
      kSource,
      OmniboxPopupWebUIPoolClient::ContentSource::kCreatedWhileOtherBusy, 1);
  histograms.ExpectBucketCount(
      kSource, OmniboxPopupWebUIPoolClient::ContentSource::kCreated, 0);
}

// A popup created after the window that held the shared popup closed with it
// is recorded as such.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       RecordsCreatedAfterHolderClosed) {
  OpenLoadedPopup(browser());
  ClosePopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  StartAutocomplete(other_browser, u"bar");
  ClosePopup(other_browser);
  ASSERT_FALSE(GetPresenter(browser())->GetWebUIContent());
  // Keeps the first window from taking the popup when it becomes active as
  // the other window closes, so the popup closes with its window.
  std::unique_ptr<OmniboxPopupDeactivationBlocker> blocker =
      GetPresenter(other_browser)->CreateDeactivationBlocker();
  ASSERT_TRUE(blocker);
  base::HistogramTester histograms;

  CloseBrowserSynchronously(other_browser);
  blocker.reset();
  // Creates the content without showing it, since only its source matters.
  ASSERT_TRUE(GetPresenter(browser())->GetOrCreateWebUIContent(
      OmniboxPopupPresenterBase::CreationReason::kShow));

  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ContentSource",
      OmniboxPopupWebUIPoolClient::ContentSource::kCreatedAfterHolderClosed, 1);
}

// Hiding a popup records how many idle copies in other windows it destroyed.
IN_PROC_BROWSER_TEST_F(OmniboxPopupShareAcrossWindowsBrowserTest,
                       RecordsCopiesDroppedOnHide) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  OpenLoadedPopup(browser());
  OpenLoadedPopup(other_browser);
  ClosePopup(other_browser);
  FlushPostedTasks();
  base::HistogramTester histograms;

  ClosePopup(browser());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !GetPresenter(other_browser)->GetWebUIContent(); }));

  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.CopiesDroppedOnHide", 1, 1);
}

// Tests that browser windows of a profile share the full WebUI popup, both in
// `OmniboxPopupFullPresenter` (param false) and `OmniboxPopupLocationBarHost`
// (param true).
class OmniboxPopupShareFullPopupAcrossWindowsBrowserTest
    : public OmniboxPopupShareAcrossWindowsBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  OmniboxPopupShareFullPopupAcrossWindowsBrowserTest() {
    full_popup_feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::internal::kWebUIOmniboxFullPopup,
        {{"Omnibox_HostUnboundedInLocationBar",
          IsUnboundedHost() ? "true" : "false"}});
  }

  void SetUpOnMainThread() override {
    OmniboxPopupShareAcrossWindowsBrowserTest::SetUpOnMainThread();
    ASSERT_EQ(IsUnboundedHost(),
              omnibox::ShouldHostUnboundedOmniboxInLocationBar());
  }

 protected:
  bool IsUnboundedHost() const { return GetParam(); }

  static LocationBarView* GetLocationBarView(BrowserWindowInterface* browser) {
    return BrowserView::GetBrowserViewForBrowser(browser)
        ->toolbar()
        ->location_bar_view();
  }

  OmniboxPopupWebUIPoolHost* GetPoolHost(BrowserWindowInterface* browser) {
    if (IsUnboundedHost()) {
      return static_cast<OmniboxPopupLocationBarHost*>(GetPopupHost(browser));
    }
    return GetPresenter(browser);
  }

  base::ScopedClosureRunner BlockRelease(BrowserWindowInterface* browser) {
    if (IsUnboundedHost()) {
      return static_cast<OmniboxPopupLocationBarHost*>(GetPopupHost(browser))
          ->BlockReleaseForTesting();
    }
    return GetPresenter(browser)->BlockReleaseForTesting();
  }

  OmniboxPopupWebUIBaseContent* GetOrCreateFullPopupContent(
      BrowserWindowInterface* browser) {
    if (IsUnboundedHost()) {
      return static_cast<OmniboxPopupLocationBarHost*>(GetPopupHost(browser))
          ->GetOrCreateWebUIContentForTesting();
    }
    return GetPresenter(browser)->GetOrCreateWebUIContent(
        OmniboxPopupPresenterBase::CreationReason::kShow);
  }

  // Clears Views focus and stored focus on `browser`, so asynchronous
  // window-manager activation events cannot restore focus to the omnibox and
  // take or re-show the popup while a test expects it to stay idle.
  static void ClearFocusAndStoredFocus(BrowserWindowInterface* browser) {
    if (views::FocusManager* focus_manager =
            GetLocationBarView(browser)->GetFocusManager()) {
      focus_manager->ClearFocus();
      focus_manager->SetStoredFocusView(nullptr);
    }
  }

  // Hides the loaded full popup of `browser` and waits until it is idle, which
  // takes the reply to the `ClearPopup()` that hiding sends. Returns the
  // popup's WebContents.
  content::WebContents* GetIdleFullPopup(BrowserWindowInterface* browser) {
    content::WebContents* contents = GetPopupContents(browser);
    CHECK(contents);
    WaitForPopupPage(contents);
    ClearFocusAndStoredFocus(browser);
    GetLocationBar(browser)
        ->GetOmniboxController()
        ->popup_state_manager()
        ->SetPopupState(OmniboxPopupState::kNone);
    GetPopupHost(browser)->Hide();
    ClearFocusAndStoredFocus(browser);
    CHECK(base::test::RunUntil(
        [&]() { return GetPoolHost(browser)->CanReleaseWebUIContents(); }));
    return contents;
  }

  // Opens a second window that skipped loading its full popup because the
  // first window has one, and returns it. The first window keeps its popup,
  // and the second has never created or painted a popup and has no focused
  // view.
  BrowserWindowInterface* CreateBrowserWithSkippedFullPopup() {
    GetIdleFullPopup(browser());
    // Keeps the new window from taking the popup when it becomes active, and
    // suppresses detached spare preloading while `browser()`'s popup is pinned
    // so `other_browser` cannot adopt a spare and fail the `CHECK` below.
    content::test::ScopedMemoryLimitOverride suppress_spare(
        "OmniboxPopupWebUIPoolSpare");
    suppress_spare.SetLimit(base::MemoryLimit::ModeratePressureThreshold());
    base::ScopedClosureRunner release_blocker = BlockRelease(browser());
    // Open a non-blank page so the new window focuses the page rather than its
    // omnibox, avoiding creating (and potentially painting) a temporary popup
    // while `browser()`'s popup is pinned.
    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), GURL("data:text/html,"),
        ui::mojom::WindowOpenDisposition::kNewWindow,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
    BrowserWindowInterface* other_browser = browser_created_observer.Wait();
    ui_test_utils::WaitUntilBrowserBecomeActive(other_browser);
    // Runs the take that activation posted while `browser()`'s popup is pinned.
    FlushPostedTasks();
    ClearFocusAndStoredFocus(other_browser);
    CHECK(!GetPopupContents(other_browser));
    return other_browser;
  }

  // Destroys the popup of `browser`, if it has one. A window that skipped
  // loading its full popup creates one if its omnibox is focused as it opens
  // while the other window's popup is busy, and may already have shown it by
  // the time window activation settles.
  void DropPopup(BrowserWindowInterface* browser) {
    ClearFocusAndStoredFocus(browser);
    if (GetPopupHost(browser)->GetWebUIContent()) {
      GetLocationBar(browser)
          ->GetOmniboxController()
          ->popup_state_manager()
          ->SetPopupState(OmniboxPopupState::kNone);
      GetPopupHost(browser)->Hide();
      // Destroys the released WebContents.
      GetPoolHost(browser)->ReleaseWebUIContents();
    }
    ClearFocusAndStoredFocus(browser);
  }

  // Replaces the hidden full popup of `browser` with a new one whose page is
  // still loading, and returns the new popup's WebContents.
  content::WebContents* ReplaceWithLoadingFullPopup(
      BrowserWindowInterface* browser) {
    // Destroys the released WebContents.
    GetPoolHost(browser)->ReleaseWebUIContents();
    CHECK(GetOrCreateFullPopupContent(browser));
    content::WebContents* contents = GetPopupContents(browser);
    CHECK(contents->IsLoading());
    return contents;
  }

  // Waits for the rebuilt searchbox's initial `RequestInputState()` ->
  // `SetInputState()` round trip to finish so it cannot arrive after
  // `queryAutocomplete()` and clear matches.
  static bool WaitForInitialInputState(content::WebContents* contents) {
    return base::test::RunUntil([&]() {
      return content::EvalJs(contents, R"(
        (() => {
          const app = document.querySelector('omnibox-full-app');
          const searchbox =
              app.shadowRoot.querySelector('omnibox-popup-searchbox');
          return searchbox.getTabId() !== null;
        })();
      )")
          .ExtractBool();
    });
  }

  // Returns the input of the last result received by the full popup searchbox.
  static std::string GetFullSearchboxResultInput(
      content::WebContents* contents) {
    return content::EvalJs(contents, R"(
      (() => {
        const app = document.querySelector('omnibox-full-app');
        const searchbox =
            app.shadowRoot.querySelector('omnibox-popup-searchbox');
        return searchbox.result ? searchbox.result.input : '';
      })();
    )")
        .ExtractString();
  }

  // Verifies that the rebuilt searchbox gets replies from its new searchbox
  // (`getPageClassification()`) and popup (`requestAimHint()`) handlers.
  static void ExpectRebuiltPopupHandlersRespond(
      content::WebContents* contents) {
    EXPECT_TRUE(content::EvalJs(contents, R"(
      (async () => {
        const app = document.querySelector('omnibox-full-app');
        await app.updateComplete;
        const searchbox =
            app.shadowRoot.querySelector('omnibox-popup-searchbox');
        const {metricSource} =
            await searchbox.pageHandler().getPageClassification();
        const {hint} = await searchbox.popupPageHandler_.requestAimHint();
        return metricSource.length > 0 && typeof hint === 'string';
      })();
    )")
                    .ExtractBool());
  }

  // Waits for the rebuilt searchbox's initial input state, sends `query` from
  // the page's searchbox, and verifies that the page receives results for it.
  // If `clear_tab_id` is true, clears `searchbox.getTabId` after initial input
  // state arrives.
  static void QueryFullSearchboxAndWaitForResult(content::WebContents* contents,
                                                 const std::string& query,
                                                 bool clear_tab_id = false) {
    EXPECT_TRUE(WaitForInitialInputState(contents));
    ASSERT_TRUE(content::ExecJs(contents, content::JsReplace(
                                              R"(
              const app = document.querySelector('omnibox-full-app');
              const searchbox =
                  app.shadowRoot.querySelector('omnibox-popup-searchbox');
              if ($2) {
                searchbox.getTabId = () => null;
              }
              searchbox.queryAutocomplete(
                  $1, /*preventInlineAutocomplete=*/false,
                  /*isOnFocus=*/false);
            )",
                                              query, clear_tab_id)));
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return GetFullSearchboxResultInput(contents) == query; }));
  }

  // Shows and hides `browser`'s full popup so hiding sends `ClearPopup()`, and
  // verifies that the rebuilt app element replies through `browser`'s handler
  // so the popup becomes releasable again.
  void ExpectClearPopupReplyOnHide(BrowserWindowInterface* browser) {
    GetPopupHost(browser)->Show();
    ASSERT_TRUE(GetPopupHost(browser)->IsShown());
    GetPopupHost(browser)->Hide();
    EXPECT_FALSE(GetPoolHost(browser)->CanReleaseWebUIContents());
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return GetPoolHost(browser)->CanReleaseWebUIContents(); }));
  }

 private:
  base::test::ScopedFeatureList full_popup_feature_list_;
};

// Tests that browser windows share the full WebUI popup with
// `WebuiOmniboxFullHandler`, which `OmniboxPopupWindowSession` rebuilds for
// each window.
class OmniboxPopupShareFullHandlerBrowserTest
    : public OmniboxPopupShareFullPopupAcrossWindowsBrowserTest {
 public:
  OmniboxPopupShareFullHandlerBrowserTest() {
    full_handler_feature_list_.InitAndEnableFeature(
        omnibox::kWebUISearchboxWithoutModelController);
  }

 private:
  base::test::ScopedFeatureList full_handler_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxPopupShareFullHandlerBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "LocationBarHost"
                                             : "PopupWidget";
                         });

// A full popup using `WebuiOmniboxFullHandler` moves to another window,
// rebuilds its app and handler for that window, and keeps working after the
// old window closes.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullHandlerBrowserTest,
                       SharesFullPopupAcrossWindows) {
  EXPECT_EQ(GetPoolHost(browser())->GetSharedPopupKind(),
            OmniboxPopupState::kFull);
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  ASSERT_TRUE(content::ExecJs(contents, kMarkAppElementScript));

  ASSERT_TRUE(GetOrCreateFullPopupContent(other_browser));
  ASSERT_EQ(GetPopupContents(other_browser), contents);
  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(contents, kHasUnmarkedAppElementScript)
        .ExtractBool();
  }));

  CloseBrowserSynchronously(browser());

  // The rebuilt searchbox gets replies from the new `WebuiOmniboxFullHandler`
  // (`getPageClassification()`) and `OmniboxPopupHandler` (`requestAimHint()`).
  ExpectRebuiltPopupHandlersRespond(contents);
  // Send a query from the page's searchbox, as typing in the popup would. The
  // page normally passes its tab id, which `WebuiOmniboxFullHandler` doesn't
  // handle yet (`SearchboxHandler::QueryAutocomplete()` DCHECKs on it), so
  // clear `getTabId()` first. This leaves the tab id query path untested.
  // TODO(crbug.com/537796795): Remove the override once
  // `WebuiOmniboxFullHandler` handles `tab_id`.
  QueryFullSearchboxAndWaitForResult(contents, "bar", /*clear_tab_id=*/true);
  ExpectClearPopupReplyOnHide(other_browser);
}

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "LocationBarHost"
                                             : "PopupWidget";
                         });

// A new window loads no full popup of its own while another window has one,
// and takes that popup once it is idle.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       NewWindowTakesIdleFullPopup) {
  EXPECT_EQ(GetPoolHost(browser())->GetSharedPopupKind(),
            OmniboxPopupState::kFull);
  content::WebContents* contents = GetIdleFullPopup(browser());

  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  // The new window either skipped creating its popup or already took it, if
  // it showed the popup for its focused omnibox.
  content::WebContents* other_contents = GetPopupContents(other_browser);
  EXPECT_TRUE(!other_contents || other_contents == contents);

  ASSERT_TRUE(GetOrCreateFullPopupContent(other_browser));
  EXPECT_EQ(GetPopupContents(other_browser), contents);
  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());
}

// Showing the popup in a window without content takes an idle full popup from
// another window and records the shared content-source and move metrics.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       ShowTakesIdleFullPopup) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  ASSERT_FALSE(GetPopupContents(other_browser));

  base::HistogramTester histograms;
  GetPopupHost(other_browser)->Show();

  EXPECT_TRUE(GetPopupHost(other_browser)->IsShown());
  EXPECT_EQ(GetPopupContents(other_browser), contents);
  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.FullWebUI.Shared.ContentSource",
      OmniboxPopupWebUIPoolClient::ContentSource::kTakenOnDemand, 1);
  histograms.ExpectTotalCount("Omnibox.Popup.FullWebUI.Shared.MoveDuration", 1);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !histograms
                .GetAllSamples("Omnibox.Popup.FullWebUI.ShowToPaint.Duration")
                .empty();
  }));
  histograms.ExpectTotalCount("Omnibox.Popup.FullWebUI.ShowToPaint.Duration",
                              1);
  histograms.ExpectTotalCount(
      "Omnibox.Popup.FullWebUI.ShowToPaint.Duration.FirstShow", 1);
  histograms.ExpectTotalCount(
      "Omnibox.Popup.FullWebUI.ShowToPaint.Duration.FirstShow.Taken", 1);
  GetPopupHost(other_browser)->Hide();
}

// Hiding a full popup drops idle surplus copies in other windows and keeps a
// copy that is still shown.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       HidingFullPopupDropsOtherIdleCopies) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  GetPopupHost(browser())->Show();
  ASSERT_TRUE(GetPopupHost(browser())->IsShown());

  GetPopupHost(other_browser)->Show();
  content::WebContents* other_contents = GetPopupContents(other_browser);
  ASSERT_TRUE(other_contents);
  ASSERT_NE(other_contents, contents);
  WaitForPopupPage(other_contents);

  // Hiding `other_browser` leaves `browser()`'s shown popup alone.
  GetIdleFullPopup(other_browser);
  FlushPostedTasks();
  EXPECT_EQ(GetPopupContents(browser()), contents);
  EXPECT_EQ(GetPopupContents(other_browser), other_contents);

  // Hiding `browser()` drops `other_browser`'s idle surplus copy.
  GetPopupHost(browser())->Hide();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !GetPopupHost(other_browser)->GetWebUIContent(); }));
  EXPECT_EQ(GetPopupContents(browser()), contents);
}

// The page of a full popup that moved to another window replaces its app
// element with one that uses the handlers for the new window.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       MovedPageRebuildsItsApp) {
  // Start `other_browser` unfocused so adopting the popup does not trigger a
  // focus handoff (`SetInputState()`) that races with `queryAutocomplete()`.
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  ASSERT_TRUE(content::ExecJs(contents, kMarkAppElementScript));

  ASSERT_TRUE(GetOrCreateFullPopupContent(other_browser));

  ASSERT_EQ(GetPopupContents(other_browser), contents);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(contents, kHasUnmarkedAppElementScript)
        .ExtractBool();
  }));
  OmniboxPopupUI* popup_ui =
      contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
  EXPECT_TRUE(popup_ui->omnibox_handler());
  EXPECT_TRUE(popup_ui->popup_handler());
  ExpectRebuiltPopupHandlersRespond(contents);
  QueryFullSearchboxAndWaitForResult(contents, "bar");
  EXPECT_EQ(GetLocationBar(other_browser)
                ->GetOmniboxController()
                ->autocomplete_controller()
                ->input()
                .text(),
            u"bar");
  // Clear the draft that `queryAutocomplete()` wrote to the omnibox so hiding
  // leaves the popup idle once `ClearPopup()` replies.
  GetLocationBar(other_browser)->Revert();
  ExpectClearPopupReplyOnHide(other_browser);
}

// A draft in the omnibox keeps the full popup in its window.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       DraftKeepsFullPopup) {
  GetIdleFullPopup(browser());

  GetLocationBar(browser())->GetOmniboxController()->edit_model()->SetUserText(
      u"draft");

  ASSERT_FALSE(GetPopupHost(browser())->IsShown());
  EXPECT_FALSE(GetPoolHost(browser())->CanReleaseWebUIContents());
}

// The full popup stays in its window while a `ClearPopup()` reply is pending.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       PendingClearKeepsFullPopup) {
  GetIdleFullPopup(browser());

  GetPopupHost(browser())->GetWebUIContent()->Clear();

  EXPECT_FALSE(GetPoolHost(browser())->CanReleaseWebUIContents());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPoolHost(browser())->CanReleaseWebUIContents(); }));
}

// Tests dropping idle full popups under memory pressure with a timeout that
// the popup of the window that was activated last has not passed yet.
class OmniboxPopupShareFullPopupPendingIdleTimeoutBrowserTest
    : public OmniboxPopupShareFullPopupAcrossWindowsBrowserTest {
 public:
  OmniboxPopupShareFullPopupPendingIdleTimeoutBrowserTest() {
    timeout_feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows,
        {{omnibox::kOmniboxWebUIPopupShareActiveWindowPopupIdleTimeout.name,
          "1h"}});
  }

 private:
  base::test::ScopedFeatureList timeout_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    OmniboxPopupShareFullPopupPendingIdleTimeoutBrowserTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "LocationBarHost" : "PopupWidget";
    });

// Dropping the idle popups keeps the full popup of the window that was
// activated last until it has been hidden for the timeout. Once it is dropped,
// `LocationBarView` stops taking focus for the WebUI omnibox until the window
// has a ready popup again.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupPendingIdleTimeoutBrowserTest,
                       DropIdlePopupsKeepsActiveWindowFullPopupUntilTimeout) {
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  WaitForPopupPage(contents);
  // Only a popup that was shown records when it was hidden.
  GetPopupHost(browser())->Show();
  ASSERT_TRUE(GetPopupHost(browser())->IsShown());
  ASSERT_EQ(GetIdleFullPopup(browser()), contents);
  OmniboxPopupUI* popup_ui =
      contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
  ASSERT_FALSE(popup_ui->last_hidden_time().is_null());
  ActivateBrowser(browser());
  FlushPostedTasks();
  LocationBarView* location_bar = GetLocationBarView(browser());
  ASSERT_TRUE(location_bar->IsFullWebUiOmniboxReady());
  OmniboxPopupWebUIPool* pool =
      OmniboxPopupWebUIPoolFactory::GetForProfile(browser()->GetProfile());

  pool->DropIdleWebUIContents();

  ASSERT_EQ(GetPopupContents(browser()), contents);
  EXPECT_TRUE(location_bar->IsFullWebUiOmniboxReady());
  EXPECT_EQ(location_bar->GetFocusBehavior(),
            views::View::FocusBehavior::ALWAYS);

  // Moves the time the popup was hidden past the timeout.
  popup_ui->set_last_hidden_time(popup_ui->last_hidden_time() - base::Hours(2));
  pool->DropIdleWebUIContents();

  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());
  EXPECT_FALSE(location_bar->IsFullWebUiOmniboxReady());
  EXPECT_EQ(location_bar->GetFocusBehavior(),
            views::View::FocusBehavior::NEVER);

  // Focusing the omnibox loads a new popup.
  location_bar->OnOmniboxFocused();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return location_bar->IsFullWebUiOmniboxReady(); }));
  EXPECT_EQ(location_bar->GetFocusBehavior(),
            views::View::FocusBehavior::ALWAYS);
}

// A window that skipped loading its full popup creates its own when its
// omnibox is focused while another window's popup is busy, since the full popup
// is only shown once its page is ready.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       SkippedPrewarmCreatesFullPopupOnFocusWhileOtherBusy) {
  content::WebContents* contents = GetIdleFullPopup(browser());
  // Keeps the first window's popup busy. Exercise the production deactivation
  // blocker on the popup widget presenter, and `BlockRelease()` on the location
  // bar host (which has no deactivation blockers).
  std::unique_ptr<OmniboxPopupDeactivationBlocker> deactivation_blocker;
  base::ScopedClosureRunner release_blocker;
  if (IsUnboundedHost()) {
    release_blocker = BlockRelease(browser());
  } else {
    deactivation_blocker = GetPresenter(browser())->CreateDeactivationBlocker();
    ASSERT_TRUE(deactivation_blocker);
  }
  BrowserWindowInterface* other_browser = CreateActiveBrowser();

  // The new window may already have focused its omnibox when it opened.
  GetLocationBarView(other_browser)->OnOmniboxFocused();

  content::WebContents* other_contents = GetPopupContents(other_browser);
  ASSERT_TRUE(other_contents);
  EXPECT_NE(other_contents, contents);
  EXPECT_EQ(GetPopupContents(browser()), contents);
}

// A window that skipped loading its full popup waits when its omnibox is
// focused while another window's popup is still loading, and takes that popup
// once it has loaded.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       SkippedPrewarmTakesLoadingFullPopupOnceLoaded) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = ReplaceWithLoadingFullPopup(browser());
  ActivateBrowser(other_browser);

  GetLocationBarView(other_browser)->OnOmniboxFocused();

  EXPECT_FALSE(GetPopupContents(other_browser));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(other_browser) == contents; }));
  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());
}

// A window waits for another window's loading full popup when that popup was
// hidden while loading, which detaches its WebContents from the popup's view.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       SkippedPrewarmTakesLoadingFullPopupDetachedOnHide) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = ReplaceWithLoadingFullPopup(browser());
  // Hiding clears the popup. A loading page has no handler to clear, so this
  // detaches the WebContents at once.
  GetPopupHost(browser())->GetWebUIContent()->Clear();
  ASSERT_FALSE(GetPopupHost(browser())->GetWebUIContent()->web_contents());
  ASSERT_TRUE(contents->IsLoading());
  ActivateBrowser(other_browser);

  GetLocationBarView(other_browser)->OnOmniboxFocused();

  EXPECT_FALSE(GetPopupContents(other_browser));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(other_browser) == contents; }));
  EXPECT_FALSE(GetPopupHost(browser())->GetWebUIContent());
}

// A window waiting for another window's loading full popup creates its own if
// that window closes first.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       SkippedPrewarmCreatesFullPopupWhenLoadingHolderCloses) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  ReplaceWithLoadingFullPopup(browser());
  ActivateBrowser(other_browser);
  GetLocationBarView(other_browser)->OnOmniboxFocused();
  ASSERT_FALSE(GetPopupContents(other_browser));

  CloseBrowserSynchronously(browser());

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(other_browser) != nullptr; }));
}

// A window that skipped loading its full popup creates its own when its
// omnibox is focused after the window that had the popup closed with it.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       SkippedPrewarmCreatesFullPopupOnFocusAfterHolderClosed) {
  GetIdleFullPopup(browser());
  // Keeps the other window from taking the popup when it becomes active as
  // the first window closes, so the popup closes with its window.
  base::ScopedClosureRunner release_blocker = BlockRelease(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  DropPopup(other_browser);
  CloseBrowserSynchronously(browser());
  release_blocker.RunAndReset();

  GetLocationBarView(other_browser)->OnOmniboxFocused();

  EXPECT_TRUE(GetPopupContents(other_browser));
}

// A window that waits for a loading full popup in another window keeps
// waiting when the popup loads while a third window is active, and takes the
// popup once it is activated itself.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       InactiveWindowWaitsForActivationToTakeFullPopup) {
  BrowserWindowInterface* waiting_browser = CreateBrowserWithSkippedFullPopup();
  // Window managers activate a new window themselves, possibly after
  // `ActivateBrowser()`, so the active window is the newest one.
  BrowserWindowInterface* active_browser = CreateActiveBrowser();
  ActivateBrowser(active_browser);
  // Gives the active window an idle loaded popup of its own, which a blocker
  // keeps there, so that it has no request of its own for the next popup and
  // cannot later hide and drop `browser()`'s popup.
  ASSERT_TRUE(GetOrCreateFullPopupContent(active_browser));
  GetIdleFullPopup(active_browser);
  base::ScopedClosureRunner release_blocker = BlockRelease(active_browser);
  // Ensures `browser()` creates a fresh loading popup rather than reusing an
  // already-loaded popup still held by `browser()` or `waiting_browser`.
  DropPopup(waiting_browser);
  DropPopup(browser());
  ASSERT_TRUE(GetOrCreateFullPopupContent(browser()));
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents->IsLoading());
  GetLocationBarView(waiting_browser)->OnOmniboxFocused();
  ASSERT_FALSE(GetPopupContents(waiting_browser));

  ASSERT_TRUE(content::WaitForLoadStop(contents));
  // Runs the task that the load posted to run a waiting client.
  FlushPostedTasks();
  EXPECT_FALSE(GetPopupContents(waiting_browser));

  ActivateBrowser(waiting_browser);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(waiting_browser) == contents; }));
}

// A window whose own full popup another window took gets one again when its
// omnibox is focused.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       WindowThatLostItsFullPopupGetsOneOnFocus) {
  content::WebContents* contents = GetIdleFullPopup(browser());
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  ASSERT_TRUE(GetOrCreateFullPopupContent(other_browser));
  ASSERT_EQ(GetPopupContents(other_browser), contents);
  ASSERT_FALSE(GetPopupHost(browser())->GetWebUIContent());

  GetLocationBarView(browser())->OnOmniboxFocused();

  EXPECT_TRUE(GetPopupContents(browser()));
}

// Focusing the omnibox of a window without a full popup takes another window's
// idle popup. Once the popup is ready in the new window, that window's
// `LocationBarView` takes focus for the WebUI omnibox and the old window's
// stops doing so.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       FocusedWindowBecomesReadyWithTakenFullPopup) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  LocationBarView* location_bar_view = GetLocationBarView(browser());
  ASSERT_TRUE(location_bar_view->IsFullWebUiOmniboxReady());
  LocationBarView* other_location_bar_view = GetLocationBarView(other_browser);
  ASSERT_FALSE(GetPopupContents(other_browser));

  other_location_bar_view->FocusLocation(/*is_user_initiated=*/true,
                                         /*clear_focus_if_failed=*/false);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetPopupContents(other_browser) == contents &&
           other_location_bar_view->IsFullWebUiOmniboxReady();
  }));
  // `LocationBarView` is the focusable proxy for a ready WebUI omnibox.
  EXPECT_EQ(other_location_bar_view->GetFocusBehavior(),
            views::View::FocusBehavior::ALWAYS);
  EXPECT_FALSE(location_bar_view->IsFullWebUiOmniboxReady());
  EXPECT_EQ(location_bar_view->GetFocusBehavior(),
            views::View::FocusBehavior::NEVER);
}

// Focusing the omnibox of a window whose full popup another window took loads
// a replacement. Once it is ready, the window's `LocationBarView` takes focus
// for the WebUI omnibox again.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       WindowThatLostItsFullPopupBecomesReadyWithReplacement) {
  content::WebContents* contents = GetIdleFullPopup(browser());
  // The newest window loses the popup below, since it is the active one and
  // some window managers don't let a test activate an older window.
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  ASSERT_TRUE(GetOrCreateFullPopupContent(other_browser));
  ASSERT_EQ(GetIdleFullPopup(other_browser), contents);
  LocationBarView* other_location_bar_view = GetLocationBarView(other_browser);
  // Keeps the take below from moving focus to the native omnibox, which would
  // start loading the replacement early.
  other_location_bar_view->GetFocusManager()->ClearFocus();
  ASSERT_TRUE(GetOrCreateFullPopupContent(browser()));
  ASSERT_EQ(GetPopupContents(browser()), contents);
  // Keeps the popup in the first window.
  base::ScopedClosureRunner release_blocker = BlockRelease(browser());
  ASSERT_FALSE(GetPopupContents(other_browser));
  ASSERT_FALSE(other_location_bar_view->IsFullWebUiOmniboxReady());
  ASSERT_EQ(other_location_bar_view->GetFocusBehavior(),
            views::View::FocusBehavior::NEVER);

  other_location_bar_view->FocusLocation(/*is_user_initiated=*/true,
                                         /*clear_focus_if_failed=*/false);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return other_location_bar_view->IsFullWebUiOmniboxReady(); }));
  EXPECT_NE(GetPopupContents(other_browser), contents);
  EXPECT_EQ(other_location_bar_view->GetFocusBehavior(),
            views::View::FocusBehavior::ALWAYS);
}

// A freshly adopted full popup stays pinned and survives a pool hide-trim
// (`DropOtherIdleWebUIContents()`, standing in for a third window's hide) while
// its omnibox is focused and `BindWindowSession()` has not yet reported the
// popup handler ready.
IN_PROC_BROWSER_TEST_P(
    OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
    AdoptedFullPopupNotDroppedByOtherWindowHideWhileBinding) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  ASSERT_TRUE(GetLocationBarView(browser())->IsFullWebUiOmniboxReady());
  ASSERT_FALSE(GetPopupContents(other_browser));

  // Drive `OnSetFocus()` and `OnOmniboxFocused()` directly so `other_browser`
  // adopts `contents` synchronously while `BindWindowSession()` is in flight.
  LocationBarView* other_location_bar = GetLocationBarView(other_browser);
  GetLocationBar(other_browser)
      ->GetOmniboxController()
      ->edit_model()
      ->OnSetFocus(/*control_down=*/false);
  other_location_bar->OnOmniboxFocused();
  ASSERT_EQ(GetPopupContents(other_browser), contents);
  ASSERT_TRUE(GetLocationBar(other_browser)
                  ->GetOmniboxController()
                  ->edit_model()
                  ->has_focus());
  OmniboxPopupUI* popup_ui =
      contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
  ASSERT_TRUE(popup_ui);
  ASSERT_TRUE(popup_ui->popup_handler());
  ASSERT_FALSE(popup_ui->is_popup_handler_ready());
  EXPECT_FALSE(GetPoolHost(other_browser)->CanReleaseWebUIContents());

  // Call `DropOtherIdleWebUIContents()` directly on the pool (standing in for a
  // third window hiding while still holding its own popup) while
  // `BindWindowSession()` is still in flight, before the renderer IPC reply
  // marks the handler ready.
  OmniboxPopupWebUIPool* pool =
      OmniboxPopupWebUIPoolFactory::GetForProfile(browser()->GetProfile());
  EXPECT_EQ(pool->DropOtherIdleWebUIContents(*GetPoolHost(browser())), 0u);
  EXPECT_EQ(GetPopupContents(other_browser), contents);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return other_location_bar->IsFullWebUiOmniboxReady(); }));
  EXPECT_EQ(GetPopupContents(other_browser), contents);
}

// Recovering from a crashed popup in `Show()` re-observes the replacement
// WebContents so `DidStopLoading()` wakes a waiting client in another window.
IN_PROC_BROWSER_TEST_P(OmniboxPopupShareFullPopupAcrossWindowsBrowserTest,
                       ShowCrashRecoveryReobservesWebContentsForWaitingClient) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* crashed_contents = GetPopupContents(browser());
  ASSERT_TRUE(crashed_contents);
  ASSERT_FALSE(GetPopupContents(other_browser));

  // Hold a release blocker across `CrashTab()`'s nested `RunLoop` so an
  // X11/Wayland activation bounce on `other_browser` cannot steal
  // `crashed_contents` before `Show()` recovers it.
  {
    base::ScopedClosureRunner release_blocker = BlockRelease(browser());
    content::CrashTab(crashed_contents);
  }
  ASSERT_TRUE(crashed_contents->IsCrashed());
  ASSERT_EQ(GetPopupContents(browser()), crashed_contents);
  ASSERT_FALSE(GetPopupContents(other_browser));

  // `Show()` calls `ShowUI()`, which replaces the crashed WebContents with a
  // fresh loading one.
  GetPopupHost(browser())->Show();
  content::WebContents* recovered_contents = GetPopupContents(browser());
  ASSERT_TRUE(recovered_contents);
  ASSERT_NE(recovered_contents, crashed_contents);
  ASSERT_TRUE(recovered_contents->IsLoading());

  // `other_browser` queues a waiting request while `recovered_contents` loads.
  // Re-observing `recovered_contents` ensures `DidStopLoading()` wakes it once
  // the load finishes.
  GetLocationBarView(other_browser)->OnOmniboxFocused();
  ASSERT_FALSE(GetPopupContents(other_browser));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(other_browser) != nullptr; }));
  GetPopupHost(browser())->Hide();
}

// Tests parking a closing window's idle popup in `OmniboxPopupWebUIPool` when
// `omnibox::kOmniboxWebUIPopupShareParkOnClose` is enabled or disabled.
class OmniboxPopupParkOnCloseBrowserTest
    : public OmniboxPopupShareAcrossWindowsBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  OmniboxPopupParkOnCloseBrowserTest() {
    park_feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows,
        {{omnibox::kOmniboxWebUIPopupShareParkOnClose.name,
          IsParkOnCloseEnabled() ? "true" : "false"}});
  }

 protected:
  bool IsParkOnCloseEnabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList park_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxPopupParkOnCloseBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "ParkOnCloseOn"
                                             : "ParkOnCloseOff";
                         });

// Closing a window holding an idle popup parks it when `park_on_close` is on
// (so the remaining window adopts it without reloading) and destroys it when
// `park_on_close` is off.
// TODO(https://crbug.com/600437779): Re-enable on Mac once fixed.
#if BUILDFLAG(IS_MAC)
#define MAYBE_ClosingWindowParksOrDropsIdlePopup \
  DISABLED_ClosingWindowParksOrDropsIdlePopup
#else
#define MAYBE_ClosingWindowParksOrDropsIdlePopup \
  ClosingWindowParksOrDropsIdlePopup
#endif
IN_PROC_BROWSER_TEST_P(OmniboxPopupParkOnCloseBrowserTest,
                       MAYBE_ClosingWindowParksOrDropsIdlePopup) {
  base::WeakPtr<content::WebContents> original_contents;
  BrowserWindowInterface* other_browser =
      CloseHolderWithSecondWindowOpen(&original_contents);
  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());

  EXPECT_EQ(pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic),
            IsParkOnCloseEnabled());
  EXPECT_EQ(static_cast<bool>(original_contents), IsParkOnCloseEnabled());

  base::HistogramTester histograms;
  StartAutocomplete(other_browser, u"bar");

  content::WebContents* adopted_contents = GetPopupContents(other_browser);
  ASSERT_TRUE(adopted_contents);
  if (IsParkOnCloseEnabled()) {
    EXPECT_EQ(adopted_contents, original_contents.get());
    EXPECT_FALSE(
        pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
    histograms.ExpectUniqueSample(
        "Omnibox.Popup.WebUI.Shared.ContentSource",
        OmniboxPopupWebUIPoolClient::ContentSource::kTakenFromParked, 1);
  } else {
    histograms.ExpectUniqueSample(
        "Omnibox.Popup.WebUI.Shared.ContentSource",
        OmniboxPopupWebUIPoolClient::ContentSource::kCreatedAfterHolderClosed,
        1);
  }
  WaitForPopupPage(adopted_contents);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(adopted_contents) == "bar"; }));
}

// Tests behavior specific to parked popups when `park_on_close` is enabled.
class OmniboxPopupParkedLifecycleBrowserTest
    : public OmniboxPopupShareAcrossWindowsBrowserTest {
 public:
  OmniboxPopupParkedLifecycleBrowserTest() {
    park_feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows,
        {{omnibox::kOmniboxWebUIPopupShareParkOnClose.name, "true"}});
  }

 private:
  base::test::ScopedFeatureList park_feature_list_;
};

// Activating a remaining empty window adopts the parked popup and records
// `kTakenFromParked` and `kAdopted`.
// TODO(https://crbug.com/600437779): Re-enable on Mac once fixed.
#if BUILDFLAG(IS_MAC)
#define MAYBE_ActivationAdoptsParkedPopup DISABLED_ActivationAdoptsParkedPopup
#else
#define MAYBE_ActivationAdoptsParkedPopup ActivationAdoptsParkedPopup
#endif
IN_PROC_BROWSER_TEST_F(OmniboxPopupParkedLifecycleBrowserTest,
                       MAYBE_ActivationAdoptsParkedPopup) {
  base::WeakPtr<content::WebContents> original_contents;
  BrowserWindowInterface* other_browser =
      CloseHolderWithSecondWindowOpen(&original_contents);
  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());
  ASSERT_TRUE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  ASSERT_TRUE(original_contents);

  base::HistogramTester histograms;
  ActivateBrowser(other_browser);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetPopupContents(other_browser) == original_contents.get();
  }));
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ContentSource",
      OmniboxPopupWebUIPoolClient::ContentSource::kTakenFromParked, 1);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ParkedOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kAdopted, 1);
}

// `OmniboxPopupWebUIPool::Shutdown()` drops any parked popup and records
// `kDroppedOnShutdown`.
IN_PROC_BROWSER_TEST_F(OmniboxPopupParkedLifecycleBrowserTest,
                       ShutdownDropsParkedPopup) {
  content::WebContents* contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  ASSERT_TRUE(GetPresenter(browser())->CanReleaseWebUIContents());
  base::WeakPtr<content::WebContents> weak_contents = contents->GetWeakPtr();

  OmniboxPopupWebUIPool local_pool;
  local_pool.ParkWebUIContentsForTesting(
      OmniboxPopupState::kClassic,
      GetPresenter(browser())->ReleaseWebUIContents());
  ASSERT_TRUE(
      local_pool.HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));

  base::HistogramTester histograms;
  local_pool.Shutdown();

  EXPECT_FALSE(weak_contents);
  EXPECT_FALSE(
      local_pool.HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ParkedOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnShutdown, 1);
}

// Taking an idle popup prefers a parked popup in the pool over stealing an
// idle popup attached to another window.
IN_PROC_BROWSER_TEST_F(OmniboxPopupParkedLifecycleBrowserTest,
                       TakePrefersParkedPopupOverOtherWindow) {
  content::WebContents* attached_contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  ASSERT_TRUE(GetPresenter(browser())->CanReleaseWebUIContents());

  // Pin `browser()`'s popup so `other_browser` creates a second popup, then
  // park `other_browser`'s popup directly in the pool.
  base::ScopedClosureRunner blocker =
      GetPresenter(browser())->BlockReleaseForTesting();
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  content::WebContents* parked_contents = OpenLoadedPopup(other_browser);
  ASSERT_NE(parked_contents, attached_contents);
  ClosePopup(other_browser);
  ASSERT_TRUE(GetPresenter(other_browser)->CanReleaseWebUIContents());
  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());
  pool->ParkWebUIContentsForTesting(
      OmniboxPopupState::kClassic,
      GetPresenter(other_browser)->ReleaseWebUIContents());
  blocker.RunAndReset();
  ASSERT_TRUE(GetPresenter(browser())->CanReleaseWebUIContents());
  ASSERT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kClassic),
            parked_contents);

  base::HistogramTester histograms;
  StartAutocomplete(other_browser, u"bar");

  EXPECT_EQ(GetPopupContents(other_browser), parked_contents);
  EXPECT_EQ(GetPopupContents(browser()), attached_contents);
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ContentSource",
      OmniboxPopupWebUIPoolClient::ContentSource::kTakenFromParked, 1);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ParkedOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kAdopted, 1);
}

// Memory pressure drops parked popups and includes them in the dropped count.
// TODO(https://crbug.com/600437779): Re-enable on Mac once fixed.
#if BUILDFLAG(IS_MAC)
#define MAYBE_MemoryPressureDropsParkedPopup \
  DISABLED_MemoryPressureDropsParkedPopup
#else
#define MAYBE_MemoryPressureDropsParkedPopup MemoryPressureDropsParkedPopup
#endif
IN_PROC_BROWSER_TEST_F(OmniboxPopupParkedLifecycleBrowserTest,
                       MAYBE_MemoryPressureDropsParkedPopup) {
  base::WeakPtr<content::WebContents> weak_contents;
  BrowserWindowInterface* other_browser =
      CloseHolderWithSecondWindowOpen(&weak_contents);

  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());
  ASSERT_TRUE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));

  base::HistogramTester histograms;
  EXPECT_EQ(pool->DropIdleWebUIContents(), 1u);
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  EXPECT_FALSE(weak_contents);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ParkedOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnMemoryPressure, 1);
}

// A parked popup whose renderer crashes is dropped immediately so the next
// window loads a fresh popup instead of adopting a crashed page.
// TODO(https://crbug.com/600437779): Re-enable on Mac once fixed.
#if BUILDFLAG(IS_MAC)
#define MAYBE_CrashedParkedPopupIsDropped DISABLED_CrashedParkedPopupIsDropped
#else
#define MAYBE_CrashedParkedPopupIsDropped CrashedParkedPopupIsDropped
#endif
IN_PROC_BROWSER_TEST_F(OmniboxPopupParkedLifecycleBrowserTest,
                       MAYBE_CrashedParkedPopupIsDropped) {
  base::WeakPtr<content::WebContents> weak_contents;
  BrowserWindowInterface* other_browser =
      CloseHolderWithSecondWindowOpen(&weak_contents);

  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());
  content::WebContents* contents = weak_contents.get();
  ASSERT_TRUE(contents);
  ASSERT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kClassic),
            contents);

  base::HistogramTester histograms;
  content::CrashTab(contents);

  // Immediately unusable before the deferred destruction task runs, and
  // destroyed once posted tasks drain.
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_contents; }));
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ParkedOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnProcessExit, 1);

  StartAutocomplete(other_browser, u"bar");
  content::WebContents* new_contents = GetPopupContents(other_browser);
  ASSERT_TRUE(new_contents);
  WaitForPopupPage(new_contents);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(new_contents) == "bar"; }));
}

// Closing the profile's last window drops any parked popup cleanly before
// profile teardown (`KeyedService::Shutdown()` and `TopChromeWebUIProfile`).
IN_PROC_BROWSER_TEST_F(OmniboxPopupParkedLifecycleBrowserTest,
                       ClosingLastIncognitoWindowDropsParkedPopup) {
  BrowserWindowInterface* incognito_first = CreateIncognitoBrowser();
  ui_test_utils::WaitUntilBrowserBecomeActive(incognito_first);
  content::WebContents* contents = OpenLoadedPopup(incognito_first);
  ClosePopup(incognito_first);
  base::WeakPtr<content::WebContents> weak_contents = contents->GetWeakPtr();

  base::ScopedClosureRunner blocker =
      GetPresenter(incognito_first)->BlockReleaseForTesting();
  BrowserWindowInterface* incognito_second =
      CreateBrowser(incognito_first->GetProfile());
  ui_test_utils::WaitUntilBrowserBecomeActive(incognito_second);
  FlushPostedTasks();
  // Keep a regular-profile window active while closing `incognito_first` so
  // `incognito_second` does not adopt the parked popup on activation.
  CreateActiveBrowser();
  FlushPostedTasks();
  blocker.RunAndReset();

  // Closing the first incognito window parks the popup while the second stays
  // open.
  CloseBrowserSynchronously(incognito_first);
  OmniboxPopupWebUIPool* incognito_pool =
      GetPool(incognito_second->GetProfile());
  ASSERT_TRUE(incognito_pool->HasParkedWebUIContentForTesting(
      OmniboxPopupState::kClassic));
  ASSERT_TRUE(weak_contents);

  // Closing the last incognito window drops the parked popup and tears down
  // the OTR profile cleanly.
  base::HistogramTester histograms;
  CloseBrowserSynchronously(incognito_second);
  EXPECT_FALSE(weak_contents);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ParkedOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnLastWindowClose, 1);
}

// Removing the last remaining host of a kind (which holds no content itself)
// drops the parked popup and still marks `holder_closed_kinds_` so a later
// window records `kCreatedAfterHolderClosed`.
IN_PROC_BROWSER_TEST_F(OmniboxPopupParkedLifecycleBrowserTest,
                       LastHostClosingDropsParkedPopupAndMarksHolderClosed) {
  OpenLoadedPopup(browser());
  ClosePopup(browser());
  ASSERT_TRUE(GetPresenter(browser())->CanReleaseWebUIContents());

  OmniboxPopupWebUIPool local_pool;
  TestOmniboxPopupWebUIPoolHost empty_host(OmniboxPopupState::kClassic);
  local_pool.AddHost(&empty_host);
  local_pool.ParkWebUIContentsForTesting(
      OmniboxPopupState::kClassic,
      GetPresenter(browser())->ReleaseWebUIContents());
  ASSERT_TRUE(
      local_pool.HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));

  base::HistogramTester histograms;
  local_pool.RemoveHost(&empty_host, OmniboxPopupState::kClassic);

  EXPECT_FALSE(
      local_pool.HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  EXPECT_TRUE(local_pool.ConsumeHolderClosed(OmniboxPopupState::kClassic));
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ParkedOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnLastWindowClose, 1);
}

// Closing a window holding an idle popup still parks it when the only other
// remaining window's popup is busy.
IN_PROC_BROWSER_TEST_F(OmniboxPopupParkedLifecycleBrowserTest,
                       ClosingWindowParksIdlePopupWhenOtherWindowBusy) {
  content::WebContents* idle_contents = OpenLoadedPopup(browser());
  base::WeakPtr<content::WebContents> weak_parked = idle_contents->GetWeakPtr();
  ClosePopup(browser());
  ASSERT_TRUE(GetPresenter(browser())->CanReleaseWebUIContents());

  base::ScopedClosureRunner blocker =
      GetPresenter(browser())->BlockReleaseForTesting();
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  content::WebContents* busy_contents = OpenLoadedPopup(other_browser);
  ASSERT_NE(busy_contents, idle_contents);
  // Keep `other_browser`'s popup busy across `browser()`'s close (as with an
  // open file picker) so closing `browser()` cannot hide `other_browser`'s
  // popup and trim the parked copy.
  std::unique_ptr<OmniboxPopupDeactivationBlocker> busy_blocker =
      GetPresenter(other_browser)->CreateDeactivationBlocker();
  ASSERT_TRUE(busy_blocker);
  ASSERT_FALSE(GetPresenter(other_browser)->CanReleaseWebUIContents());
  blocker.RunAndReset();

  CloseBrowserSynchronously(browser());

  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());
  EXPECT_FALSE(GetPresenter(other_browser)->CanReleaseWebUIContents());
  ASSERT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kClassic),
            idle_contents);
  ASSERT_TRUE(weak_parked);

  // Hiding `other_browser`'s popup trims the redundant parked copy and records
  // `CopiesDroppedOnHide`.
  base::HistogramTester histograms;
  busy_blocker.reset();
  ClosePopup(other_browser);
  FlushPostedTasks();

  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  EXPECT_FALSE(weak_parked);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.CopiesDroppedOnHide", 1, 1);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.ParkedOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnHide, 1);
}

// Closing a window holding an idle popup destroys it instead of parking it when
// another remaining window already holds an idle popup.
IN_PROC_BROWSER_TEST_F(OmniboxPopupParkedLifecycleBrowserTest,
                       ClosingWindowDoesNotParkWhenOtherWindowHasIdlePopup) {
  content::WebContents* first_contents = OpenLoadedPopup(browser());
  ClosePopup(browser());
  ASSERT_TRUE(GetPresenter(browser())->CanReleaseWebUIContents());
  base::WeakPtr<content::WebContents> weak_first = first_contents->GetWeakPtr();

  base::ScopedClosureRunner blocker =
      GetPresenter(browser())->BlockReleaseForTesting();
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  content::WebContents* second_contents = OpenLoadedPopup(other_browser);
  ASSERT_NE(second_contents, first_contents);
  ClosePopup(other_browser);
  // Drain hide-trimming while `blocker` keeps `browser()`'s popup alive, so
  // both windows hold idle popups when `browser()` closes.
  FlushPostedTasks();
  ASSERT_TRUE(GetPresenter(other_browser)->CanReleaseWebUIContents());
  blocker.RunAndReset();
  ASSERT_TRUE(GetPresenter(browser())->CanReleaseWebUIContents());

  CloseBrowserSynchronously(browser());

  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  EXPECT_FALSE(weak_first);
  EXPECT_EQ(GetPopupContents(other_browser), second_contents);
}

// Tests prewarm-skipping against a parked popup when windows prewarm eagerly.
class OmniboxPopupParkOnCloseEagerBrowserTest
    : public OmniboxPopupShareAcrossWindowsEagerBrowserTest {
 public:
  OmniboxPopupParkOnCloseEagerBrowserTest() {
    // Disable spare preloading so `BlockReleaseForTesting()` does not fill the
    // parked slot with a detached spare before the holder closes.
    park_feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows,
        {{omnibox::kOmniboxWebUIPopupShareParkOnClose.name, "true"},
         {omnibox::kOmniboxWebUIPopupShareSparePopup.name, "false"}});
  }

 private:
  base::test::ScopedFeatureList park_feature_list_;
};

// A new window skips prewarming when the profile's only popup of that kind is
// parked in the pool.
// TODO(https://crbug.com/600437779): Re-enable on Mac once fixed.
#if BUILDFLAG(IS_MAC)
#define MAYBE_NewWindowSkipsPrewarmWhenOnlyPopupIsParked \
  DISABLED_NewWindowSkipsPrewarmWhenOnlyPopupIsParked
#else
#define MAYBE_NewWindowSkipsPrewarmWhenOnlyPopupIsParked \
  NewWindowSkipsPrewarmWhenOnlyPopupIsParked
#endif
IN_PROC_BROWSER_TEST_F(OmniboxPopupParkOnCloseEagerBrowserTest,
                       MAYBE_NewWindowSkipsPrewarmWhenOnlyPopupIsParked) {
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  WaitForPopupPage(contents);

  BrowserWindowInterface* other_browser = CloseIdleHolderWithSecondWindowOpen();
  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());
  ASSERT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kClassic),
            contents);
  ASSERT_FALSE(GetPopupContents(other_browser));

  base::HistogramTester histograms;
  BrowserWindowInterface* third_browser =
      CreateBrowser(other_browser->GetProfile());
  ui_test_utils::WaitUntilBrowserBecomeActive(third_browser);
  FlushPostedTasks();

  histograms.ExpectBucketCount(
      "Omnibox.Popup.WebUI.Shared.ContentSource",
      OmniboxPopupWebUIPoolClient::ContentSource::kPrewarmSkipped, 1);
  histograms.ExpectBucketCount(
      "Omnibox.Popup.WebUI.Shared.ContentSource",
      OmniboxPopupWebUIPoolClient::ContentSource::kCreated, 0);
  histograms.ExpectBucketCount(
      "Omnibox.Popup.WebUI.Shared.ContentSource",
      OmniboxPopupWebUIPoolClient::ContentSource::kCreatedAfterHolderClosed, 0);
  content::WebContents* third_contents = GetPopupContents(third_browser);
  EXPECT_TRUE(!third_contents || third_contents == contents);
}

// Tests parking a closing window's idle full WebUI popup, both in
// `OmniboxPopupFullPresenter` and `OmniboxPopupLocationBarHost`.
class OmniboxPopupParkFullPopupOnCloseBrowserTest
    : public OmniboxPopupShareFullPopupAcrossWindowsBrowserTest {
 public:
  OmniboxPopupParkFullPopupOnCloseBrowserTest() {
    park_feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows,
        {{omnibox::kOmniboxWebUIPopupShareParkOnClose.name, "true"}});
  }

 private:
  base::test::ScopedFeatureList park_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxPopupParkFullPopupOnCloseBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "LocationBarHost"
                                             : "PopupWidget";
                         });

// Closing a window holding an idle full popup parks it so the remaining window
// adopts it, becomes ready without loading a new page, and answers queries.
// TODO(https://crbug.com/600437779): Re-enable on Mac once fixed.
#if BUILDFLAG(IS_MAC)
#define MAYBE_ClosingWindowParksFullPopup DISABLED_ClosingWindowParksFullPopup
#else
#define MAYBE_ClosingWindowParksFullPopup ClosingWindowParksFullPopup
#endif
IN_PROC_BROWSER_TEST_P(OmniboxPopupParkFullPopupOnCloseBrowserTest,
                       MAYBE_ClosingWindowParksFullPopup) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  ASSERT_TRUE(GetPoolHost(browser())->CanReleaseWebUIContents());
  // Keep a separate-profile window active while closing inactive `browser()`
  // so `other_browser` does not adopt the parked popup on activation. Hold a
  // release blocker across `CreateIncognitoBrowser()` so any X11/Wayland
  // activation bounce on `other_browser` before `active_incognito` settles
  // cannot steal `contents` before `browser()` closes.
  base::ScopedClosureRunner blocker = BlockRelease(browser());
  BrowserWindowInterface* active_incognito = CreateIncognitoBrowser();
  ui_test_utils::WaitUntilBrowserBecomeActive(active_incognito);
  FlushPostedTasks();
  blocker.RunAndReset();
  ASSERT_EQ(GetPopupContents(browser()), contents);
  ASSERT_FALSE(GetPopupContents(other_browser));
  ASSERT_TRUE(GetPoolHost(browser())->CanReleaseWebUIContents());

  CloseBrowserSynchronously(browser());

  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());
  ASSERT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kFull),
            contents);

  base::HistogramTester histograms;
  LocationBarView* other_location_bar = GetLocationBarView(other_browser);
  other_location_bar->OnOmniboxFocused();

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return GetPopupContents(other_browser) == contents &&
           other_location_bar->IsFullWebUiOmniboxReady();
  }));
  EXPECT_FALSE(pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kFull));
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.FullWebUI.Shared.ContentSource",
      OmniboxPopupWebUIPoolClient::ContentSource::kTakenFromParked, 1);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.FullWebUI.Shared.ParkedOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kAdopted, 1);
  ExpectRebuiltPopupHandlersRespond(contents);
  QueryFullSearchboxAndWaitForResult(contents, "bar");
}

// A window waiting on a loading parked full popup is woken instead of stranded
// when memory pressure drops the parked popup.
IN_PROC_BROWSER_TEST_P(OmniboxPopupParkFullPopupOnCloseBrowserTest,
                       WaitingClientWokenWhenLoadingParkedPopupDropped) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* loading_contents =
      ReplaceWithLoadingFullPopup(browser());
  base::WeakPtr<content::WebContents> weak_loading =
      loading_contents->GetWeakPtr();
  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());
  pool->ParkWebUIContentsForTesting(
      OmniboxPopupState::kFull, GetPoolHost(browser())->ReleaseWebUIContents());
  ASSERT_TRUE(loading_contents->IsLoading());

  GetLocationBarView(other_browser)->OnOmniboxFocused();
  EXPECT_FALSE(GetPopupContents(other_browser));

  EXPECT_EQ(pool->DropIdleWebUIContents(), 1u);
  EXPECT_FALSE(weak_loading);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(other_browser) != nullptr; }));
}

// A window waiting on a loading parked full popup is woken instead of stranded
// when the parked popup's renderer crashes.
IN_PROC_BROWSER_TEST_P(OmniboxPopupParkFullPopupOnCloseBrowserTest,
                       WaitingClientWokenWhenLoadingParkedPopupCrashes) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  base::WeakPtr<content::WebContents> weak_contents = contents->GetWeakPtr();
  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());
  pool->ParkWebUIContentsForTesting(
      OmniboxPopupState::kFull, GetPoolHost(browser())->ReleaseWebUIContents());
  // Reload the already-committed parked page so it is loading in a live
  // renderer process when `CrashTab()` terminates it.
  contents->GetController().Reload(content::ReloadType::NORMAL,
                                   /*check_for_repost=*/false);
  ASSERT_TRUE(contents->IsLoading());

  GetLocationBarView(other_browser)->OnOmniboxFocused();
  EXPECT_FALSE(GetPopupContents(other_browser));

  content::CrashTab(contents);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_contents; }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(other_browser) != nullptr; }));
}

// A window waiting on a loading parked full popup is woken by
// `ParkedPopup::DidStopLoading()` and adopts it once the reload finishes.
IN_PROC_BROWSER_TEST_P(OmniboxPopupParkFullPopupOnCloseBrowserTest,
                       WaitingClientAdoptsLoadingParkedPopupWhenLoadFinishes) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  OmniboxPopupWebUIPool* pool = GetPool(other_browser->GetProfile());
  pool->ParkWebUIContentsForTesting(
      OmniboxPopupState::kFull, GetPoolHost(browser())->ReleaseWebUIContents());
  contents->GetController().Reload(content::ReloadType::NORMAL,
                                   /*check_for_repost=*/false);
  ASSERT_TRUE(contents->IsLoading());

  GetLocationBarView(other_browser)->OnOmniboxFocused();
  EXPECT_FALSE(GetPopupContents(other_browser));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(other_browser) == contents; }));
  EXPECT_FALSE(pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kFull));
}

// Closing a window with an idle popup does not park it when another window
// already has a hidden popup of the same kind still loading.
IN_PROC_BROWSER_TEST_P(
    OmniboxPopupParkFullPopupOnCloseBrowserTest,
    ClosingWindowDoesNotParkWhenOtherHostHasHiddenLoadingPopup) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  ASSERT_TRUE(GetPoolHost(browser())->CanReleaseWebUIContents());
  // Hold a release blocker while creating a hidden popup in `other_browser` so
  // it starts loading a fresh WebContents instead of adopting `browser()`'s.
  {
    base::ScopedClosureRunner blocker = BlockRelease(browser());
    ASSERT_TRUE(GetOrCreateFullPopupContent(other_browser));
  }
  content::WebContents* other_contents = GetPopupContents(other_browser);
  ASSERT_TRUE(other_contents);
  ASSERT_FALSE(GetPoolHost(other_browser)->IsShown());
  ASSERT_TRUE(other_contents->IsLoading());
  ASSERT_FALSE(GetPoolHost(other_browser)->CanReleaseWebUIContents());

  OmniboxPopupWebUIPool local_pool;
  local_pool.AddHost(GetPoolHost(browser()));
  local_pool.AddHost(GetPoolHost(other_browser));
  ASSERT_TRUE(GetPoolHost(browser())->CanReleaseWebUIContents());

  local_pool.RemoveHost(GetPoolHost(browser()), OmniboxPopupState::kFull);

  EXPECT_FALSE(
      local_pool.HasParkedWebUIContentForTesting(OmniboxPopupState::kFull));
  EXPECT_TRUE(GetPoolHost(browser())->GetWebUIContent());
  local_pool.RemoveHost(GetPoolHost(other_browser), OmniboxPopupState::kFull);
}

// Closing a window with an idle popup still parks it when the other window's
// loading popup is shown, since a shown popup stays in use by its window.
IN_PROC_BROWSER_TEST_P(OmniboxPopupParkFullPopupOnCloseBrowserTest,
                       ClosingWindowParksWhenOtherHostHasShownLoadingPopup) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  content::WebContents* idle_contents = GetPopupContents(browser());
  ASSERT_TRUE(idle_contents);
  ASSERT_TRUE(GetPoolHost(browser())->CanReleaseWebUIContents());
  {
    base::ScopedClosureRunner blocker = BlockRelease(browser());
    ASSERT_TRUE(GetOrCreateFullPopupContent(other_browser));
  }
  GetPopupHost(other_browser)->Show();
  content::WebContents* other_contents = GetPopupContents(other_browser);
  ASSERT_TRUE(other_contents);
  ASSERT_TRUE(GetPoolHost(other_browser)->IsShown());
  ASSERT_TRUE(other_contents->IsLoading());
  ASSERT_FALSE(GetPoolHost(other_browser)->CanReleaseWebUIContents());

  OmniboxPopupWebUIPool local_pool;
  local_pool.AddHost(GetPoolHost(browser()));
  local_pool.AddHost(GetPoolHost(other_browser));
  ASSERT_TRUE(GetPoolHost(browser())->CanReleaseWebUIContents());

  local_pool.RemoveHost(GetPoolHost(browser()), OmniboxPopupState::kFull);

  EXPECT_EQ(local_pool.GetParkedWebContentsForTesting(OmniboxPopupState::kFull),
            idle_contents);
  EXPECT_FALSE(GetPopupContents(browser()));
  GetPopupHost(other_browser)->Hide();
  local_pool.RemoveHost(GetPoolHost(other_browser), OmniboxPopupState::kFull);
}

// Tests preloading a detached spare (`n+1`) popup in `OmniboxPopupWebUIPool`
// when `omnibox::kOmniboxWebUIPopupShareSparePopup` is enabled.
class OmniboxPopupSparePopupBrowserTest
    : public SparePopupTestBase<OmniboxPopupShareAcrossWindowsBrowserTest> {
 public:
  OmniboxPopupSparePopupBrowserTest() {
    InitSpareFeatures(
        {{omnibox::kOmniboxWebUIPopupShareParkOnClose.name, "false"},
         {omnibox::kOmniboxWebUIPopupShareDropIdleOnMemoryPressure.name,
          "false"}},
        {{omnibox::kOmniboxWebUIPopupDeferCreation, {}}});
  }
};

// A single-window profile does not preload an unadoptable detached spare when
// its only window shows a popup.
IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupBrowserTest,
                       SingleWindowDoesNotPreloadSpare) {
  std::unique_ptr<OmniboxPopupDeactivationBlocker> busy_blocker =
      OpenBusyPopup(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetPresenter(browser())->IsWidgetPresentedForTesting();
  }));
  FlushPostedTasks();

  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  busy_blocker.reset();
  ClosePopup(browser());
}

// When a shown popup leaves no popup of its kind idle and another window of
// that kind has none, the pool preloads a detached spare with no window
// handlers until another window adopts it.
IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupBrowserTest,
                       PreloadsDetachedSpareAndAttachesOnFirstUse) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  BusyWithSpare s;
  ASSERT_NO_FATAL_FAILURE(
      SetUpBusyWindowWithSpare(other_browser, {browser()}, s));
  OmniboxPopupUI* popup_ui =
      s.spare->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
  ASSERT_TRUE(popup_ui);
  // While parked, the page connects its `WindowSessionClient` but gets no
  // window-bound handlers until a window adopts it.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return popup_ui->HasWindowSessionClientForTesting(); }));
  EXPECT_FALSE(popup_ui->omnibox_handler());
  EXPECT_FALSE(popup_ui->popup_handler());

  base::HistogramTester histograms;
  StartAutocomplete(browser(), u"bar");

  EXPECT_EQ(GetPopupContents(browser()), s.spare.get());
  EXPECT_EQ(GetPopupContents(other_browser), s.busy_contents.get());
  constexpr char kSource[] = "Omnibox.Popup.WebUI.Shared.ContentSource";
  histograms.ExpectBucketCount(
      kSource, OmniboxPopupWebUIPoolClient::ContentSource::kTakenFromSpare, 1);
  histograms.ExpectBucketCount(
      kSource, OmniboxPopupWebUIPoolClient::ContentSource::kTakenFromParked, 0);
  histograms.ExpectBucketCount(
      kSource, OmniboxPopupWebUIPoolClient::ContentSource::kCreated, 0);
  histograms.ExpectBucketCount(
      kSource,
      OmniboxPopupWebUIPoolClient::ContentSource::kCreatedWhileOtherBusy, 0);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.SpareOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kAdopted, 1);
  WaitForPopupPage(s.spare.get());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(s.spare.get()) == "bar"; }));
  s.busy_blocker.reset();
  ClosePopup(browser());
  ClosePopup(other_browser);
}

// Showing each window's popup keeps the pool maintaining one detached spare
// (`n+1`) while an empty window remains, and closing the last empty window
// drops the unadoptable spare.
IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupBrowserTest,
                       CreatesSpareWhenActivePopupBecomesBusy) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  BrowserWindowInterface* third_browser = CreateActiveBrowser();
  BusyWithSpare s;
  ASSERT_NO_FATAL_FAILURE(
      SetUpBusyWindowWithSpare(third_browser, {browser(), other_browser}, s));
  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());

  // Second window adopts and shows the first spare while `third_browser`'s
  // popup stays shown and `browser()` remains empty.
  std::unique_ptr<OmniboxPopupDeactivationBlocker> second_blocker =
      GetPresenter(other_browser)->CreateDeactivationBlocker();
  ASSERT_TRUE(second_blocker);
  StartAutocomplete(other_browser, u"bar");
  ASSERT_EQ(GetPopupContents(other_browser), s.spare.get());
  ASSERT_TRUE(GetPopupHost(other_browser)->IsShown());

  // Pool preloads a replacement detached spare (`n+1`) for empty `browser()`
  // while both other windows' popups are shown.
  content::WebContents* second_spare = WaitForLoadedSpare(
      pool, OmniboxPopupState::kClassic, s.busy_contents.get());
  ASSERT_TRUE(second_spare);
  EXPECT_NE(second_spare, s.spare.get());
  base::WeakPtr<content::WebContents> weak_second = second_spare->GetWeakPtr();

  // Closing the last empty window leaves all remaining hosts populated, so the
  // pool drops the now-unadoptable spare.
  base::HistogramTester histograms;
  CloseBrowserSynchronously(browser());
  EXPECT_FALSE(weak_second);
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.SpareOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnLastWindowClose, 1);

  second_blocker.reset();
  s.busy_blocker.reset();
  ClosePopup(other_browser);
  ClosePopup(third_browser);
}

// Switching between windows while a popup is idle moves the attached popup
// instead of adopting the parked spare, avoiding hide-trim destruction and
// reload churn on every window switch.
IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupBrowserTest,
                       SwitchingIdleWindowsMovesAttachedPopupWithoutChurn) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  BusyWithSpare s;
  ASSERT_NO_FATAL_FAILURE(
      SetUpBusyWindowWithSpare(other_browser, {browser()}, s));
  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());

  s.busy_blocker.reset();
  ClosePopup(other_browser);
  FlushPostedTasks();
  ASSERT_EQ(GetPopupContents(other_browser), s.busy_contents.get());
  ASSERT_FALSE(GetPopupContents(browser()));
  ASSERT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kClassic),
            s.spare.get());

  base::HistogramTester histograms;
  StartAutocomplete(browser(), u"bar");
  EXPECT_EQ(GetPopupContents(browser()), s.busy_contents.get());
  EXPECT_FALSE(GetPopupContents(other_browser));
  EXPECT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kClassic),
            s.spare.get());
  ClosePopup(browser());
  FlushPostedTasks();
  EXPECT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kClassic),
            s.spare.get());

  StartAutocomplete(other_browser, u"baz");
  EXPECT_EQ(GetPopupContents(other_browser), s.busy_contents.get());
  EXPECT_FALSE(GetPopupContents(browser()));
  EXPECT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kClassic),
            s.spare.get());
  ClosePopup(other_browser);
  FlushPostedTasks();

  constexpr char kSource[] = "Omnibox.Popup.WebUI.Shared.ContentSource";
  EXPECT_EQ(
      histograms.GetBucketCount(
          kSource, OmniboxPopupWebUIPoolClient::ContentSource::kTakenOnDemand),
      2);
  histograms.ExpectBucketCount(
      kSource, OmniboxPopupWebUIPoolClient::ContentSource::kTakenFromSpare, 0);
  histograms.ExpectBucketCount(
      kSource, OmniboxPopupWebUIPoolClient::ContentSource::kCreated, 0);
  histograms.ExpectTotalCount("Omnibox.Popup.WebUI.Shared.CopiesDroppedOnHide",
                              0);
  histograms.ExpectTotalCount("Omnibox.Popup.WebUI.Shared.SpareOutcome", 0);
}

// Moderate memory pressure drops a parked spare and suppresses new spares even
// with `drop_idle_on_memory_pressure` off, and crashing a spare drops it
// cleanly without a reload loop.
IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupBrowserTest,
                       MemoryPressureAndCrashDropSpare) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  BusyWithSpare s;
  ASSERT_NO_FATAL_FAILURE(
      SetUpBusyWindowWithSpare(other_browser, {browser()}, s));
  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());

  // Moderate memory pressure delivered through the `MultiMemoryConsumer` spare
  // registration drops the spare (keeping `other_browser`'s shown popup) and
  // suppresses recreation while the lowered limit remains active.
  content::test::ScopedMemoryLimitOverride memory_limit(
      "OmniboxPopupWebUIPoolSpare");
  {
    base::HistogramTester histograms;
    memory_limit.SetLimit(base::MemoryLimit::ModeratePressureThreshold());
    memory_limit.NotifyReleaseMemory();
    FlushPostedTasks();
    EXPECT_FALSE(s.spare);
    EXPECT_FALSE(
        pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
    EXPECT_EQ(GetPopupContents(other_browser), s.busy_contents.get());
    histograms.ExpectUniqueSample(
        "Omnibox.Popup.WebUI.Shared.SpareOutcome",
        OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnMemoryPressure, 1);
  }

  // While memory pressure stays at moderate, hiding and re-showing does not
  // preload a replacement spare.
  ClosePopup(other_browser);
  StartAutocomplete(other_browser, u"bar");
  ASSERT_TRUE(GetPopupHost(other_browser)->IsShown());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetPresenter(other_browser)->IsWidgetPresentedForTesting();
  }));
  FlushPostedTasks();
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));

  // Lowering the memory limit after spare creation is queued cancels the
  // pending task via `OnUpdateMemoryLimit()` instead of allocating a spare
  // under pressure.
  memory_limit.ClearLimit();
  pool->OnPopupPresented(OmniboxPopupState::kClassic);
  memory_limit.SetLimit(base::MemoryLimit::ModeratePressureThreshold());
  FlushPostedTasks();
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));

  // Clearing pressure and showing again triggers a fresh spare; crashing that
  // spare drops it without recreating it in a loop.
  memory_limit.ClearLimit();
  ClosePopup(other_browser);
  StartAutocomplete(other_browser, u"baz");
  ASSERT_TRUE(GetPopupHost(other_browser)->IsShown());
  content::WebContents* second_spare = WaitForLoadedSpare(
      pool, OmniboxPopupState::kClassic, s.busy_contents.get());
  ASSERT_TRUE(second_spare);
  ASSERT_TRUE(content::WaitForLoadStop(GetPopupContents(other_browser)));
  base::WeakPtr<content::WebContents> weak_second = second_spare->GetWeakPtr();

  base::HistogramTester crash_histograms;
  content::CrashTab(second_spare);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_second; }));
  FlushPostedTasks();
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  crash_histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.SpareOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnProcessExit, 1);
  s.busy_blocker.reset();
  ClosePopup(other_browser);
}

// Closing a window that holds the only idle popup while another window's popup
// is busy and a third window is empty preloads a replacement spare when
// `park_on_close` is off.
IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupBrowserTest,
                       ClosingIdleWindowWhileOtherWindowBusyPreloadsSpare) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  BrowserWindowInterface* third_browser = CreateActiveBrowser();
  BusyWithSpare s;
  ASSERT_NO_FATAL_FAILURE(
      SetUpBusyWindowWithSpare(third_browser, {browser(), other_browser}, s));
  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());

  // Second window activates and adopts the spare as an idle attached popup,
  // leaving the parked slot empty while `browser()` stays empty.
  ActivateBrowser(other_browser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(other_browser) == s.spare.get(); }));
  ASSERT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));

  // Closing `other_browser` destroys its idle popup (`park_on_close` is off)
  // while `third_browser` is still busy and `browser()` is empty, so the pool
  // preloads a fresh spare.
  CloseBrowserSynchronously(other_browser);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic);
  }));
  s.busy_blocker.reset();
  ClosePopup(third_browser);
}

// Closing a populated window while every remaining window already holds a popup
// drops any parked spare (e.g. a spare that was still loading when the second
// window created its own popup) instead of leaving it unadoptable.
IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupBrowserTest,
                       ClosingPopulatedWindowDropsUnadoptableSpare) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  BusyWithSpare s;
  ASSERT_NO_FATAL_FAILURE(
      SetUpBusyWindowWithSpare(other_browser, {browser()}, s));
  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());

  // Reload the spare so `TakeParkedWebUIContents()` skips it while loading and
  // `browser()` creates its own popup, leaving both windows populated alongside
  // the parked spare.
  s.spare->GetController().Reload(content::ReloadType::NORMAL,
                                  /*check_for_repost=*/false);
  ASSERT_TRUE(s.spare->IsLoading());
  content::WebContents* first_contents = nullptr;
  std::unique_ptr<OmniboxPopupDeactivationBlocker> first_blocker =
      OpenBusyPopup(browser(), &first_contents);
  ASSERT_TRUE(first_contents);
  ASSERT_NE(first_contents, s.spare.get());
  ASSERT_TRUE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));

  base::HistogramTester histograms;
  // Keep `first_blocker` alive across close so `browser()` closes while its
  // popup is still shown instead of hiding and trimming the spare first.
  CloseBrowserSynchronously(browser());
  first_blocker.reset();

  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  EXPECT_FALSE(s.spare);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.SpareOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnLastWindowClose, 1);

  s.busy_blocker.reset();
  ClosePopup(other_browser);
}

// Closing the last incognito window tears down its spare popup cleanly before
// profile shutdown.
IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupBrowserTest,
                       IncognitoSpareTearsDownCleanlyOnClose) {
  BrowserWindowInterface* incognito_first = CreateIncognitoBrowser();
  ui_test_utils::WaitUntilBrowserBecomeActive(incognito_first);
  BrowserWindowInterface* incognito_second =
      CreateBrowser(incognito_first->GetProfile());
  ui_test_utils::WaitUntilBrowserBecomeActive(incognito_second);

  BusyWithSpare s;
  ASSERT_NO_FATAL_FAILURE(
      SetUpBusyWindowWithSpare(incognito_second, {incognito_first}, s));

  // Keep a regular-profile window active while closing `incognito_second` so
  // `incognito_first` does not adopt the spare on activation before closing.
  CreateActiveBrowser();
  FlushPostedTasks();
  s.busy_blocker.reset();
  CloseBrowserSynchronously(incognito_second);
  ASSERT_TRUE(s.spare);

  base::HistogramTester histograms;
  CloseBrowserSynchronously(incognito_first);
  EXPECT_FALSE(s.spare);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.SpareOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kDroppedOnLastWindowClose, 1);
}

// Hiding a popup with `spare_popup` enabled drops surplus idle attached copies
// in other windows while keeping the parked spare across hide cycles.
IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupBrowserTest,
                       HidingPopupKeepsParkedSpareAndDropsSurplusAttachedCopy) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  BrowserWindowInterface* third_browser = CreateActiveBrowser();
  BusyWithSpare s;
  ASSERT_NO_FATAL_FAILURE(
      SetUpBusyWindowWithSpare(third_browser, {browser(), other_browser}, s));
  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());

  std::unique_ptr<OmniboxPopupDeactivationBlocker> other_blocker =
      GetPresenter(other_browser)->CreateDeactivationBlocker();
  ASSERT_TRUE(other_blocker);
  StartAutocomplete(other_browser, u"bar");
  ASSERT_EQ(GetPopupContents(other_browser), s.spare.get());
  content::WebContents* second_spare = WaitForLoadedSpare(
      pool, OmniboxPopupState::kClassic, s.busy_contents.get());
  ASSERT_TRUE(second_spare);
  ASSERT_NE(second_spare, s.spare.get());

  // Hiding `other_browser` leaves `other_browser` with an idle attached copy
  // while `third_browser` is busy; hiding `third_browser` then trims
  // `other_browser`'s attached copy while keeping `second_spare` parked for
  // empty `browser()`.
  other_blocker.reset();
  ClosePopup(other_browser);
  FlushPostedTasks();
  ASSERT_EQ(GetPopupContents(other_browser), s.spare.get());
  ASSERT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kClassic),
            second_spare);

  base::HistogramTester histograms;
  s.busy_blocker.reset();
  ClosePopup(third_browser);
  FlushPostedTasks();

  EXPECT_FALSE(GetPopupContents(other_browser));
  EXPECT_EQ(GetPopupContents(third_browser), s.busy_contents.get());
  EXPECT_EQ(pool->GetParkedWebContentsForTesting(OmniboxPopupState::kClassic),
            second_spare);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.WebUI.Shared.CopiesDroppedOnHide", 1, 1);
  histograms.ExpectTotalCount("Omnibox.Popup.WebUI.Shared.SpareOutcome", 0);
}

// Closing the window that holds the only popup with `park_on_close` disabled
// does not cold-load a detached spare and still records
// `kCreatedAfterHolderClosed`.
IN_PROC_BROWSER_TEST_F(
    OmniboxPopupSparePopupBrowserTest,
    ClosingLastHolderWithParkOnCloseOffDoesNotColdLoadSpare) {
  {
    std::unique_ptr<OmniboxPopupDeactivationBlocker> busy_blocker =
        OpenBusyPopup(browser());
  }
  ClosePopup(browser());
  ActivateBrowser(browser());
  FlushPostedTasks();
  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());
  ASSERT_TRUE(GetPopupContents(browser()));
  ASSERT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));

  base::ScopedClosureRunner blocker =
      GetPresenter(browser())->BlockReleaseForTesting();
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  // Keep a separate-profile window active while closing `browser()` so
  // `other_browser` does not adopt the popup on activation. Wait for its
  // deferred prewarm to finish before starting `HistogramTester` so it cannot
  // record `ContentSource::kCreated` during `browser()`'s teardown.
  BrowserWindowInterface* active_incognito = CreateIncognitoBrowser();
  ui_test_utils::WaitUntilBrowserBecomeActive(active_incognito);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetPopupContents(active_incognito) != nullptr; }));
  FlushPostedTasks();
  // Drop any spare created (or adopted by `other_browser` on activation) while
  // `blocker` held `browser()`'s popup unreleasable, keeping `browser()`'s
  // idle popup as the only `kClassic` one.
  ClearPopupContent(other_browser);
  pool->DropIdleWebUIContents();
  blocker.RunAndReset();
  ASSERT_TRUE(GetPopupContents(browser()));
  ASSERT_FALSE(GetPopupContents(other_browser));
  ASSERT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));

  // Start recording before closing `browser()` in case `other_browser`'s
  // deferred prewarm creates the replacement popup during `FlushPostedTasks()`.
  base::HistogramTester histograms;
  CloseBrowserSynchronously(browser());
  FlushPostedTasks();

  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  StartAutocomplete(other_browser, u"bar");
  constexpr char kSource[] = "Omnibox.Popup.WebUI.Shared.ContentSource";
  histograms.ExpectBucketCount(
      kSource,
      OmniboxPopupWebUIPoolClient::ContentSource::kCreatedAfterHolderClosed, 1);
  histograms.ExpectBucketCount(
      kSource, OmniboxPopupWebUIPoolClient::ContentSource::kTakenFromParked, 0);
  histograms.ExpectBucketCount(
      kSource, OmniboxPopupWebUIPoolClient::ContentSource::kTakenFromSpare, 0);
  ClosePopup(other_browser);
}

// Tests preloading and adopting a detached spare full WebUI (`kFull`) popup,
// both in `OmniboxPopupFullPresenter` and `OmniboxPopupLocationBarHost`.
class OmniboxPopupSpareFullPopupBrowserTest
    : public SparePopupTestBase<
          OmniboxPopupShareFullPopupAcrossWindowsBrowserTest> {
 public:
  OmniboxPopupSpareFullPopupBrowserTest() {
    InitSpareFeatures(
        {{omnibox::kOmniboxWebUIPopupShareParkOnClose.name, "false"}});
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxPopupSpareFullPopupBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "LocationBarHost"
                                             : "PopupWidget";
                         });

IN_PROC_BROWSER_TEST_P(OmniboxPopupSpareFullPopupBrowserTest,
                       PreloadsAndAdoptsDetachedFullSpare) {
  BrowserWindowInterface* other_browser = CreateBrowserWithSkippedFullPopup();
  // Pin `first_contents` on `browser()` across `DropIdleWebUIContents()` and
  // `Show()`, and hold a deactivation blocker when using the popup widget so
  // X11/Wayland activation events do not auto-hide it.
  base::ScopedClosureRunner release_blocker = BlockRelease(browser());
  std::unique_ptr<OmniboxPopupDeactivationBlocker> busy_blocker;
  if (!IsUnboundedHost()) {
    busy_blocker = GetPresenter(browser())->CreateDeactivationBlocker();
    ASSERT_TRUE(busy_blocker);
  }
  content::WebContents* first_contents = GetPopupContents(browser());
  ASSERT_TRUE(first_contents);
  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());
  pool->DropIdleWebUIContents();
  ASSERT_EQ(GetPopupContents(browser()), first_contents);
  ASSERT_FALSE(pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kFull));

  GetPopupHost(browser())->Show();
  ASSERT_TRUE(GetPopupHost(browser())->IsShown());
  content::WebContents* spare_contents =
      WaitForLoadedSpare(pool, OmniboxPopupState::kFull, first_contents);
  ASSERT_TRUE(spare_contents);
  OmniboxPopupUI* spare_ui =
      spare_contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
  ASSERT_TRUE(spare_ui);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return spare_ui->HasWindowSessionClientForTesting(); }));

  base::HistogramTester histograms;
  std::unique_ptr<OmniboxPopupDeactivationBlocker> other_blocker;
  if (!IsUnboundedHost()) {
    other_blocker = GetPresenter(other_browser)->CreateDeactivationBlocker();
    ASSERT_TRUE(other_blocker);
  }
  LocationBarView* other_location_bar = GetLocationBarView(other_browser);
  GetLocationBar(other_browser)
      ->GetOmniboxController()
      ->edit_model()
      ->OnSetFocus(/*control_down=*/false);
  other_location_bar->OnOmniboxFocused();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetPopupContents(other_browser) == spare_contents &&
           other_location_bar->IsFullWebUiOmniboxReady();
  }));
  histograms.ExpectBucketCount(
      "Omnibox.Popup.FullWebUI.Shared.ContentSource",
      OmniboxPopupWebUIPoolClient::ContentSource::kTakenFromSpare, 1);
  histograms.ExpectUniqueSample(
      "Omnibox.Popup.FullWebUI.Shared.SpareOutcome",
      OmniboxPopupWebUIPool::ParkedPopupOutcome::kAdopted, 1);
  ASSERT_TRUE(GetPopupHost(other_browser)->GetWebUIContent());
  EXPECT_FALSE(GetPopupHost(other_browser)->GetWebUIContent()->EscClosesUI());
  input::NativeWebKeyboardEvent esc_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now());
  esc_event.windows_key_code = ui::VKEY_ESCAPE;
  EXPECT_EQ(GetPopupHost(other_browser)
                ->GetWebUIContent()
                ->contents_wrapper()
                ->PreHandleKeyboardEvent(spare_contents, esc_event),
            content::KeyboardEventProcessingResult::NOT_HANDLED);
  other_blocker.reset();
  busy_blocker.reset();
  release_blocker.RunAndReset();
  GetPopupHost(browser())->Hide();
}

// With `create_on_focus` deferral and `spare_popup` both enabled, host
// registration on startup does not preload a detached spare before the first
// popup is created.
class OmniboxPopupSparePopupOnFocusDeferBrowserTest
    : public SparePopupTestBase<OmniboxPopupShareAcrossWindowsBrowserTest> {
 public:
  OmniboxPopupSparePopupOnFocusDeferBrowserTest() {
    InitSpareFeatures(
        {}, {{omnibox::kOmniboxWebUIPopupDeferCreation,
              {{omnibox::kOmniboxWebUIPopupCreateOnFocus.name, "true"}}}});
  }
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupOnFocusDeferBrowserTest,
                       DeferCreationDoesNotPreloadSpareOnStartup) {
  // Open two OTR browsers on non-NTP URLs so neither omnibox is focused on
  // startup and their pool starts empty despite having two registered hosts.
  Profile* otr_profile =
      browser()->GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  auto create_non_ntp_otr = [&]() {
    BrowserWindowInterface* otr_browser = CreateBrowserWindowForTesting(
        BrowserWindowCreateParams(otr_profile, /*from_user_gesture=*/true));
    chrome::AddSelectedTabWithURL(otr_browser, GURL("data:text/html,page"),
                                  ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
    otr_browser->GetWindow()->Show();
    ui_test_utils::WaitUntilBrowserBecomeActive(otr_browser);
    return otr_browser;
  };
  BrowserWindowInterface* otr_first = create_non_ntp_otr();
  BrowserWindowInterface* otr_second = create_non_ntp_otr();
  FlushPostedTasks();

  OmniboxPopupWebUIPool* pool = GetPool(otr_profile);
  EXPECT_FALSE(GetPopupContents(otr_first));
  EXPECT_FALSE(GetPopupContents(otr_second));
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));

  // Once one window creates and shows its popup, the pool preloads a spare for
  // the remaining empty window.
  std::unique_ptr<OmniboxPopupDeactivationBlocker> busy_blocker =
      OpenBusyPopup(otr_second);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic);
  }));
  busy_blocker.reset();
  ClosePopup(otr_second);
  CloseBrowserSynchronously(otr_second);
  CloseBrowserSynchronously(otr_first);
}

// With `spare_popup` disabled, the pool does not preload a detached spare.
class OmniboxPopupSparePopupDisabledBrowserTest
    : public SparePopupTestBase<OmniboxPopupShareAcrossWindowsBrowserTest> {
 public:
  OmniboxPopupSparePopupDisabledBrowserTest() {
    InitSpareFeatures(
        {{omnibox::kOmniboxWebUIPopupShareSparePopup.name, "false"}},
        {{omnibox::kOmniboxWebUIPopupDeferCreation, {}}});
  }
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupSparePopupDisabledBrowserTest,
                       DoesNotPreloadSpareWhenParamOff) {
  BrowserWindowInterface* other_browser = CreateActiveBrowser();
  ClearPopupContent(browser());
  std::unique_ptr<OmniboxPopupDeactivationBlocker> busy_blocker =
      OpenBusyPopup(other_browser);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetPresenter(other_browser)->IsWidgetPresentedForTesting();
  }));
  FlushPostedTasks();
  OmniboxPopupWebUIPool* pool = GetPool(browser()->GetProfile());
  EXPECT_FALSE(
      pool->HasParkedWebUIContentForTesting(OmniboxPopupState::kClassic));
  busy_blocker.reset();
  ClosePopup(other_browser);
}
