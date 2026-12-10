// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_media_toolbar_button.h"

#include "base/test/run_until.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/global_media_controls/media_toolbar_button_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/global_media_controls/media_dialog_view.h"
#include "chrome/browser/ui/views/toolbar/test_support/media_toolbar_button_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view_test_base.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/views/controls/webview/webview.h"

class WebUIMediaToolbarButtonInteractiveTest
    : public WebUIToolbarWebViewTestBase {
 public:
  WebUIMediaToolbarButtonInteractiveTest()
      : WebUIToolbarWebViewTestBase(
            {features::kInitialWebUI, ::features::kWebUIMediaButton,
             features::kSkipIPCChannelPausingForNonGuests,
             features::kWebUIInProcessResourceLoadingV2},
            {}) {}
};

IN_PROC_BROWSER_TEST_F(WebUIMediaToolbarButtonInteractiveTest,
                       MediaButtonClickedAndRightClicked) {
  WebUIToolbarWebView* webui_toolbar_view = GetWebUIToolbarWebView(browser());
  ASSERT_TRUE(webui_toolbar_view);

  auto* media_button = static_cast<WebUIMediaToolbarButton*>(
      webui_toolbar_view->GetMediaToolbarButton());
  ASSERT_TRUE(media_button);

  media_button->GetController()->ShowToolbarButton();

  content::WebContents* web_contents =
      webui_toolbar_view->GetWebViewForTesting()->GetWebContents();
  ASSERT_TRUE(web_contents);

  // 1. Verify media button is visible, tracked, and not highlighted.
  ASSERT_TRUE(WaitForTrackedElementVisible(kToolbarMediaButtonElementId));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               web_contents,
               "(() => {"
               "  const media = "
               "document.querySelector('toolbar-app')?.shadowRoot"
               "                    ?.querySelector('#media');"
               "  const btn = "
               "media?.shadowRoot?.querySelector('toolbar-chip-button');"
               "  return !!media && !!btn && btn.checkVisibility() &&"
               "         !media.classList.contains('anchor-highlight') &&"
               "         !btn.hasAttribute('is-menu-open');"
               "})()")
        .ExtractBool();
  }));

  // 2. Click the media button to show the bubble.
  EXPECT_TRUE(
      content::ExecJs(web_contents,
                      "document.querySelector('toolbar-app').shadowRoot"
                      "    .querySelector('#media').shadowRoot"
                      "    .querySelector('toolbar-chip-button').click();"));

  // 3. Verify MediaDialogView is showing and button is highlighted.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return MediaDialogView::IsShowing() &&
           content::EvalJs(web_contents,
                           "document.querySelector('toolbar-app').shadowRoot"
                           "    .querySelector('#media')"
                           "    .classList.contains('anchor-highlight')")
               .ExtractBool();
  }));

  // 4. Close the dialog and verify highlight is removed.
  MediaDialogView::HideDialog();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !MediaDialogView::IsShowing() &&
           content::EvalJs(web_contents,
                           "!document.querySelector('toolbar-app').shadowRoot"
                           "    .querySelector('#media')"
                           "    .classList.contains('anchor-highlight')")
               .ExtractBool();
  }));

  // 5. Right-click (contextmenu) the media button to show the context menu.
  EXPECT_TRUE(
      content::ExecJs(web_contents,
                      "document.querySelector('toolbar-app').shadowRoot"
                      "    .querySelector('#media').shadowRoot"
                      "    .querySelector('toolbar-chip-button').dispatchEvent("
                      "        new MouseEvent('contextmenu', {button: 2, "
                      "bubbles: true, composed: true}));"));

  // 6. Verify context menu is running and button has is-menu-open.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return media_button->menu_runner_ &&
           media_button->menu_runner_->IsRunning() &&
           content::EvalJs(web_contents,
                           "document.querySelector('toolbar-app').shadowRoot"
                           "    .querySelector('#media').shadowRoot"
                           "    .querySelector('toolbar-chip-button')"
                           "    .hasAttribute('is-menu-open')")
               .ExtractBool();
  }));

  // 7. Close context menu and verify is-menu-open is removed.
  media_button->menu_runner_->Cancel();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return (!media_button->menu_runner_ ||
            !media_button->menu_runner_->IsRunning()) &&
           content::EvalJs(web_contents,
                           "!document.querySelector('toolbar-app').shadowRoot"
                           "    .querySelector('#media').shadowRoot"
                           "    .querySelector('toolbar-chip-button')"
                           "    .hasAttribute('is-menu-open')")
               .ExtractBool();
  }));

  // 8. Verify toggling the dialog open, closed, and immediately back open via
  // MediaToolbarButtonTestAccessor::Click().
  // Because there are no active media sessions in this test, closing the dialog
  // in step 4 hid the media button via
  // MediaToolbarButtonController::OnMediaDialogClosed.
  MediaToolbarButtonTestAccessor accessor(browser());
  EXPECT_FALSE(accessor.IsVisible());
  media_button->GetController()->ShowToolbarButton();
  EXPECT_TRUE(accessor.IsVisible());
  accessor.Click();
  EXPECT_TRUE(MediaDialogView::IsShowing());
  accessor.Click();
  EXPECT_FALSE(MediaDialogView::IsShowing());
  EXPECT_FALSE(accessor.IsVisible());
  media_button->GetController()->ShowToolbarButton();
  EXPECT_TRUE(accessor.IsVisible());
  accessor.Click();
  EXPECT_TRUE(MediaDialogView::IsShowing());
  MediaDialogView::HideDialog();
}
