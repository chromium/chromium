// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"

namespace {

// Returns the input of the last result that the classic popup page received.
constexpr char kPageResultInputScript[] = R"(
  (() => {
    const result = document.querySelector('omnibox-popup-app').result_;
    return result ? result.input : '';
  })();
)";

}  // namespace

// Tests moving the classic WebUI popup's WebContents from one browser window's
// presenter to another's.
class OmniboxPopupPresenterMoveBrowserTest : public InProcessBrowserTest {
 public:
  OmniboxPopupPresenterMoveBrowserTest() {
    feature_list_.InitWithFeatures(
        {omnibox::internal::kWebUIOmniboxPopup,
         omnibox::kOmniboxWebUIPopupShareAcrossWindows},
        {features::kWebUILocationBar});
  }

 protected:
  static LocationBarView* GetLocationBar(BrowserWindowInterface* browser) {
    return BrowserView::GetBrowserViewForBrowser(browser)
        ->toolbar()
        ->location_bar_view();
  }

  static OmniboxPopupPresenterBase* GetPresenter(
      BrowserWindowInterface* browser) {
    return GetLocationBar(browser)->GetOmniboxPopupPresenterForTesting();
  }

  // Runs an omnibox query in `browser` whose synchronous matches open the
  // suggestion popup.
  static void StartAutocomplete(BrowserWindowInterface* browser,
                                const std::u16string& text) {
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
        GetPresenter(browser)->GetWebUIContent();
    return content ? content->GetWrappedWebContents() : nullptr;
  }

  // Opens and closes the suggestion popup of `browser()` and waits until its
  // page has bound its handlers. Returns the popup's WebContents.
  content::WebContents* CreateLoadedPopupContents() {
    StartAutocomplete(browser(), u"foo");
    content::WebContents* contents = GetPopupContents(browser());
    CHECK(contents);
    CHECK(content::WaitForLoadStop(contents));
    OmniboxPopupUI* popup_ui =
        contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
    CHECK(base::test::RunUntil([&]() {
      return popup_ui->omnibox_handler() && popup_ui->popup_handler();
    }));
    ClosePopup(browser());
    return contents;
  }

  // Creates a second browser window without letting the profile pool take
  // `browser()`'s popup on activation, and drops any popup the new window
  // created itself.
  BrowserWindowInterface* CreateBrowserWithoutPopup() {
    base::ScopedClosureRunner release_blocker =
        GetPresenter(browser())->BlockReleaseForTesting();
    BrowserWindowInterface* other_browser =
        CreateBrowser(browser()->GetProfile());
    ui_test_utils::WaitUntilBrowserBecomeActive(other_browser);
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
    if (GetPresenter(other_browser)->GetWebUIContent()) {
      GetPresenter(other_browser)->Hide();
      GetPresenter(other_browser)->ReleaseWebUIContents();
    }
    return other_browser;
  }

  static void MovePopup(BrowserWindowInterface* from,
                        BrowserWindowInterface* to) {
    GetPresenter(to)->AdoptWebUIContents(
        GetPresenter(from)->ReleaseWebUIContents());
  }

  static std::string GetPageResultInput(content::WebContents* contents) {
    return content::EvalJs(contents, kPageResultInputScript).ExtractString();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// The other window shows the moved popup without loading a new page, and the
// window that released it has no content left.
IN_PROC_BROWSER_TEST_F(OmniboxPopupPresenterMoveBrowserTest,
                       OtherWindowShowsMovedPopup) {
  content::WebContents* contents = CreateLoadedPopupContents();
  BrowserWindowInterface* other_browser = CreateBrowserWithoutPopup();

  MovePopup(browser(), other_browser);

  EXPECT_FALSE(GetPresenter(browser())->GetWebUIContent());
  EXPECT_EQ(GetPopupContents(other_browser), contents);

  StartAutocomplete(other_browser, u"bar");
  EXPECT_TRUE(GetPresenter(other_browser)->IsShown());
  EXPECT_EQ(GetPopupContents(other_browser), contents);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(contents) == "bar"; }));
}

// The window that released its popup creates a new one when it next needs
// it while the other window's popup is busy.
IN_PROC_BROWSER_TEST_F(OmniboxPopupPresenterMoveBrowserTest,
                       OldWindowCreatesNewPopup) {
  content::WebContents* contents = CreateLoadedPopupContents();
  BrowserWindowInterface* other_browser = CreateBrowserWithoutPopup();
  MovePopup(browser(), other_browser);
  base::ScopedClosureRunner release_blocker =
      GetPresenter(other_browser)->BlockReleaseForTesting();

  StartAutocomplete(browser(), u"bar");

  content::WebContents* new_contents = GetPopupContents(browser());
  ASSERT_TRUE(new_contents);
  EXPECT_NE(new_contents, contents);
  EXPECT_EQ(GetPopupContents(other_browser), contents);
}

// Closing the window that created the popup keeps the moved popup working in
// the other window.
IN_PROC_BROWSER_TEST_F(OmniboxPopupPresenterMoveBrowserTest,
                       MovedPopupOutlivesOldWindow) {
  content::WebContents* contents = CreateLoadedPopupContents();
  base::WeakPtr<content::WebContents> weak_contents = contents->GetWeakPtr();
  BrowserWindowInterface* other_browser = CreateBrowserWithoutPopup();
  MovePopup(browser(), other_browser);

  CloseBrowserSynchronously(browser());

  ASSERT_TRUE(weak_contents);
  StartAutocomplete(other_browser, u"bar");
  EXPECT_EQ(GetPopupContents(other_browser), contents);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(contents) == "bar"; }));
}

// A popup can move back to the window that created it.
IN_PROC_BROWSER_TEST_F(OmniboxPopupPresenterMoveBrowserTest, MovesBack) {
  content::WebContents* contents = CreateLoadedPopupContents();
  BrowserWindowInterface* other_browser = CreateBrowserWithoutPopup();
  MovePopup(browser(), other_browser);

  MovePopup(other_browser, browser());

  EXPECT_FALSE(GetPresenter(other_browser)->GetWebUIContent());
  StartAutocomplete(browser(), u"bar");
  EXPECT_EQ(GetPopupContents(browser()), contents);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetPageResultInput(contents) == "bar"; }));
}

// Tests moving the full WebUI popup's WebContents from one browser window's
// presenter to another's.
class OmniboxPopupFullPresenterMoveBrowserTest
    : public OmniboxPopupPresenterMoveBrowserTest {
 public:
  OmniboxPopupFullPresenterMoveBrowserTest() {
    full_feature_list_.InitAndEnableFeature(
        omnibox::internal::kWebUIOmniboxFullPopup);
  }

 private:
  base::test::ScopedFeatureList full_feature_list_;
};

// The full popup moves to the other window without loading a new page, and
// the window that released it creates a new one when it next needs it while
// the other window's popup is busy.
IN_PROC_BROWSER_TEST_F(OmniboxPopupFullPresenterMoveBrowserTest,
                       MovesFullPopup) {
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  ASSERT_TRUE(content::WaitForLoadStop(contents));
  // The full popup shows while the omnibox has focus, as in a new window.
  GetPresenter(browser())->Hide();
  BrowserWindowInterface* other_browser = CreateBrowserWithoutPopup();

  MovePopup(browser(), other_browser);

  EXPECT_FALSE(GetPresenter(browser())->GetWebUIContent());
  EXPECT_EQ(GetPopupContents(other_browser), contents);

  base::ScopedClosureRunner release_blocker =
      GetPresenter(other_browser)->BlockReleaseForTesting();
  OmniboxPopupWebUIBaseContent* new_content =
      GetPresenter(browser())->GetOrCreateWebUIContent(
          OmniboxPopupPresenterBase::CreationReason::kShow);
  ASSERT_TRUE(new_content);
  EXPECT_NE(new_content->GetWrappedWebContents(), contents);
}

// Adopting a loaded full popup routes focus in the new window to WebUI, and
// releasing it lets the old window's native omnibox take focus again.
IN_PROC_BROWSER_TEST_F(OmniboxPopupFullPresenterMoveBrowserTest,
                       MovingFullPopupMovesWebUIFocus) {
  content::WebContents* contents = GetPopupContents(browser());
  ASSERT_TRUE(contents);
  ASSERT_TRUE(content::WaitForLoadStop(contents));
  OmniboxPopupUI* popup_ui =
      contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return popup_ui->omnibox_handler() && popup_ui->popup_handler();
  }));
  GetPresenter(browser())->Hide();
  BrowserWindowInterface* other_browser = CreateBrowserWithoutPopup();
  EXPECT_FALSE(GetLocationBar(other_browser)->IsFullWebUiOmniboxReady());
  EXPECT_FALSE(GetLocationBar(other_browser)->IsFocusable());
  EXPECT_TRUE(GetLocationBar(other_browser)->omnibox_view()->IsFocusable());

  MovePopup(browser(), other_browser);

  LocationBarView* other_location_bar = GetLocationBar(other_browser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return other_location_bar->IsFullWebUiOmniboxReady(); }));
  EXPECT_TRUE(other_location_bar->IsFocusable());
  EXPECT_FALSE(other_location_bar->omnibox_view()->IsFocusable());
  LocationBarView* location_bar = GetLocationBar(browser());
  EXPECT_FALSE(location_bar->IsFullWebUiOmniboxReady());
  EXPECT_FALSE(location_bar->IsFocusable());
  EXPECT_TRUE(location_bar->omnibox_view()->IsFocusable());
}
