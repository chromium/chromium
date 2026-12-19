// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/webui_pinned_toolbar_actions.h"

#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/translate/translate_bubble_test_utils.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/toolbar/webui_pinned_toolbar_actions_test_base.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/translate/core/browser/translate_step.h"
#include "components/translate/core/common/translate_errors.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/actions/actions.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/test/ui_controls.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/bubble/bubble_anchor.h"

class WebUIPinnedToolbarActionsInteractiveUiTest
    : public WebUIPinnedToolbarActionsTestBase,
      public testing::WithParamInterface<bool> {};

IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsInteractiveUiTest,
                       HighlightOnShowTranslateBubble) {
  actions::ActionId action_id = kActionShowTranslate;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowTranslate;

  // Pin Translate action.
  PinAction(action_id, mojom_action);

  // Show translate bubble.
  BrowserWindow::FromBrowser(browser())->ShowTranslateBubble(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      translate::TRANSLATE_STEP_BEFORE_TRANSLATE, "fr", "en",
      translate::TranslateErrors::NONE, true);

  // Verify it's highlighted.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(mojom_action,
                                "return !!btn && "
                                "btn.hasAttribute('is-menu-open');")
        .ExtractBool();
  }));

  // Verify it's not reported as pressed, matching native
  // PinnedActionToolbarButton, which only changes its checked state in
  // UpdateActionState().
  EXPECT_TRUE(EvalJsOnPinnedAction(
                  mojom_action,
                  "return innerBtn.getAttribute('aria-pressed') === 'false';")
                  .ExtractBool());
}

IN_PROC_BROWSER_TEST_P(WebUIPinnedToolbarActionsInteractiveUiTest,
                       ClickSuppressionOnTranslateBubble) {
  // Pin another action.
  PinAction(kActionCopyUrl,
            toolbar_ui_api::mojom::PinnedToolbarAction::kCopyUrl);

  actions::ActionId action_id = kActionShowTranslate;
  toolbar_ui_api::mojom::PinnedToolbarAction mojom_action =
      toolbar_ui_api::mojom::PinnedToolbarAction::kShowTranslate;

  if (GetParam()) {
    // Pin Translate action.
    PinAction(action_id, mojom_action);
  } else {
    // Pop out Translate action.
    GetPinnedToolbarActions()->ShowActionEphemerallyInToolbar(action_id, true);
    base::RunLoop run_loop;
    GetPinnedToolbarActions()->PostOrQueueActionAfterAnimation(
        run_loop.QuitClosure());
    run_loop.Run();
  }

  actions::ActionItem* action_item = actions::ActionManager::Get().FindAction(
      action_id, BrowserActions::From(browser())->root_action_item());
  ASSERT_TRUE(action_item);

  for (bool close_before_pointerdown : {false, true}) {
    // Show translate bubble.
    BrowserWindow::FromBrowser(browser())->ShowTranslateBubble(
        browser()->GetTabStripModel()->GetActiveWebContents(),
        translate::TRANSLATE_STEP_BEFORE_TRANSLATE, "fr", "en",
        translate::TranslateErrors::NONE, true);

    // Verify it's highlighted and action item is showing bubble.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return action_item->GetIsShowingBubble() &&
             EvalJsOnPinnedAction(mojom_action,
                                  "return !!btn && "
                                  "btn.hasAttribute('is-menu-open') && "
                                  "actionEl.trackedHighlighted;")
                 .ExtractBool();
    }));

    if (close_before_pointerdown) {
      ASSERT_TRUE(
          EvalJsOnPinnedAction(
              mojom_action,
              "window.beforeCloseTime = performance.now(); return true;")
              .ExtractBool());
      translate::test_utils::CloseCurrentBubble(browser());
      ASSERT_TRUE(base::test::RunUntil([&]() {
        return EvalJsOnPinnedAction(
                   mojom_action,
                   "return actionEl.highlightTracker.lastUnhighlightedTime >= "
                   "window.beforeCloseTime;")
            .ExtractBool();
      }));
      // Set lastUnhighlightedTime to 10s in the future in case of a slow bot.
      ASSERT_TRUE(EvalJsOnPinnedAction(
                      mojom_action,
                      "actionEl.highlightTracker.lastUnhighlightedTime = "
                      "performance.now() + 10000; return true;")
                      .ExtractBool());
    }

    EXPECT_TRUE(EvalJsOnPinnedAction(
                    mojom_action,
                    "btn.dispatchEvent(new PointerEvent('pointerdown', "
                    "{bubbles: true, cancelable: true, view: window, "
                    "button: 0, pointerType: 'mouse'}));"
                    "return true;")
                    .ExtractBool());
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return EvalJsOnPinnedAction(
                 mojom_action,
                 "return actionEl.highlightTracker.skipNextClick_;")
          .ExtractBool();
    }));

    if (!close_before_pointerdown) {
      translate::test_utils::CloseCurrentBubble(browser());
    }

    EXPECT_TRUE(
        EvalJsOnPinnedAction(mojom_action,
                             "btn.dispatchEvent(new PointerEvent('click', "
                             "{bubbles: true, cancelable: true, view: window, "
                             "button: 0, pointerType: 'mouse'}));"
                             "return true;")
            .ExtractBool());

    // Verify that the bubble remains closed and suppression prevents it from
    // reopening.
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return !action_item->GetIsShowingBubble() &&
             EvalJsOnPinnedAction(mojom_action,
                                  "return !!btn && "
                                  "!actionEl.trackedHighlighted;")
                 .ExtractBool();
    }));
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebUIPinnedToolbarActionsInteractiveUiTest,
                         testing::Bool());

// Tests that a button's hover highlight doesn't stay visible after its context
// menu is dismissed by clicking elsewhere. This needs special handling on
// Windows and ChromeOS: the context menu holds mouse capture, so the toolbar
// renderer never gets a mouse exit event when the pointer leaves the button
// while the menu is open, and Blink keeps matching `:hover` on the button after
// the menu closes.
//
// Not run on Mac, where context menus are native NSMenus that run their own
// nested event loop while open, so the test can't drive or observe the menu
// with synthetic input. On Mac bots, the button also never shows its hover
// highlight in response to the synthetic mouse move.
#if !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(WebUIPinnedToolbarActionsInteractiveUiTest,
                       NoStaleHoverHighlightAfterContextMenuCloses) {
  constexpr actions::ActionId kActionId = kActionPrint;
  constexpr toolbar_ui_api::mojom::PinnedToolbarAction kMojomAction =
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint;
  // The hover highlight is painted by #background::before.
  constexpr char kHoverHighlightOpacityJs[] =
      "return getComputedStyle(btn.shadowRoot.querySelector('#background'), "
      "'::before').opacity;";
  constexpr char kIsMenuOpenJs[] = "return btn.hasAttribute('is-menu-open');";

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  PinAction(kActionId, kMojomAction);
  const ui::TrackedElement* const button_element =
      GetToolbarBubbleAnchor(kActionId).GetIfElement();
  ASSERT_TRUE(button_element);

  // Hover the button with real mouse input, and wait for the highlight to
  // finish fading in.
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      button_element->GetScreenBounds().CenterPoint()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(kMojomAction, kHoverHighlightOpacityJs)
               .ExtractString() == "1";
  }));

  // Open the context menu with a real right-click.
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::RIGHT, ui_controls::DOWN | ui_controls::UP));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(kMojomAction, kIsMenuOpenJs).ExtractBool();
  }));

  // An open context menu highlights the button but doesn't mark it pressed.
  EXPECT_TRUE(EvalJsOnPinnedAction(
                  kMojomAction,
                  "return innerBtn.getAttribute('aria-pressed') === 'false';")
                  .ExtractBool());

  // Move the mouse off the toolbar, to a point on the page that the menu (which
  // opens down and to the right of the button) doesn't cover, then click there
  // to dismiss the menu.
  const gfx::Rect contents_bounds =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetContentsView()
          ->GetBoundsInScreen();
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      gfx::Point(contents_bounds.x() + 20, contents_bounds.bottom() - 20)));
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !EvalJsOnPinnedAction(kMojomAction, kIsMenuOpenJs).ExtractBool();
  }));

  // On Windows and ChromeOS `:hover` may still match the button here, but its
  // highlight must fade out. If it doesn't, this times out.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJsOnPinnedAction(kMojomAction, kHoverHighlightOpacityJs)
               .ExtractString() == "0";
  }));
}
#endif  // !BUILDFLAG(IS_MAC)
