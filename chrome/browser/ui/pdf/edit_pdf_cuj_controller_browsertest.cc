// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/pdf/edit_pdf_cuj_controller.h"

#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom-shared.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace pdf {
namespace {

using EntryMode = EditPdfCujController::EntryMode;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

struct EventRecorder {
  // `browser` must be non-null and is not retained beyond construction.
  explicit EventRecorder(BrowserWindowInterface* browser) {
    const ui::ElementContext ctx = BrowserElements::From(browser)->GetContext();
    auto* const tracker = ui::ElementTracker::GetElementTracker();
    for (ui::CustomElementEventType event :
         {kEditPdfEnteredDrawModeEventId, kEditPdfEnteredTextModeEventId,
          kEditPdfSavedEventId, kEditPdfExitedDirtyEventId,
          kEditPdfExitedCleanEventId}) {
      subscriptions.push_back(tracker->AddCustomEventCallback(
          event, kBrowserViewElementId, ctx,
          base::BindRepeating(
              [](std::vector<ui::CustomElementEventType>* out,
                 ui::CustomElementEventType ev,
                 ui::TrackedElement* /*element*/) { out->push_back(ev); },
              base::Unretained(&events), event)));
    }
  }
  std::vector<ui::CustomElementEventType> Take() {
    return std::exchange(events, {});
  }

  std::vector<ui::CustomElementEventType> events;
  // Declared after `events` so subscriptions unregister before destruction.
  std::vector<base::CallbackListSubscription> subscriptions;
};

using EditPdfCujControllerBrowserTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(EditPdfCujControllerBrowserTest, LifecycleTransitions) {
  EventRecorder rec(browser());
  content::WebContents* wc =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Save is ignored when clean or cleared after undo-all; dirty Save completes
  // and trailing clean/exit signals are no-ops.
  EditPdfCujController::OnEnteredAnnotationMode(wc, EntryMode::kDraw);
  EXPECT_NE(EditPdfCujController::FromWebContents(wc), nullptr);
  EditPdfCujController::OnEditedSaveSucceeded(wc);
  EditPdfCujController::OnDirtyStateChanged(wc, true);
  EditPdfCujController::OnDirtyStateChanged(wc, false);
  EditPdfCujController::OnEditedSaveSucceeded(wc);
  EXPECT_NE(EditPdfCujController::FromWebContents(wc), nullptr);
  EditPdfCujController::OnDirtyStateChanged(wc, true);
  EditPdfCujController::OnEditedSaveSucceeded(wc);
  EXPECT_EQ(EditPdfCujController::FromWebContents(wc), nullptr);
  EditPdfCujController::OnDirtyStateChanged(wc, false);
  EditPdfCujController::OnExitedAnnotationMode(wc);
  EXPECT_THAT(rec.Take(), ElementsAre(kEditPdfEnteredDrawModeEventId,
                                      kEditPdfSavedEventId));

  // Dirty toggle-off stays active (re-entry no-op); undo-all -> toggle-off
  // emits ExitedDirty; clean toggle-off emits ExitedClean.
  EditPdfCujController::OnEnteredAnnotationMode(wc, EntryMode::kDraw);
  EditPdfCujController::OnDirtyStateChanged(wc, true);
  EditPdfCujController::OnExitedAnnotationMode(wc);
  EditPdfCujController::OnEnteredAnnotationMode(wc, EntryMode::kText);
  EditPdfCujController::OnDirtyStateChanged(wc, false);
  EditPdfCujController::OnExitedAnnotationMode(wc);
  EditPdfCujController::OnEnteredAnnotationMode(wc, EntryMode::kText);
  EditPdfCujController::OnExitedAnnotationMode(wc);
  EXPECT_THAT(
      rec.Take(),
      ElementsAre(kEditPdfEnteredDrawModeEventId, kEditPdfExitedDirtyEventId,
                  kEditPdfEnteredTextModeEventId, kEditPdfExitedCleanEventId));

  // Save Original (dirty only) and navigation emit ExitedDirty or ExitedClean.
  EditPdfCujController::OnEnteredAnnotationMode(wc, EntryMode::kDraw);
  EditPdfCujController::OnSaveOriginalClicked(wc);
  EditPdfCujController::OnDirtyStateChanged(wc, true);
  EditPdfCujController::OnSaveOriginalClicked(wc);
  EditPdfCujController::OnEnteredAnnotationMode(wc, EntryMode::kDraw);
  EditPdfCujController::OnDirtyStateChanged(wc, true);
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version")));
  EXPECT_EQ(EditPdfCujController::FromWebContents(wc), nullptr);
  EditPdfCujController::OnEnteredAnnotationMode(wc, EntryMode::kDraw);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));
  EXPECT_EQ(EditPdfCujController::FromWebContents(wc), nullptr);
  EXPECT_THAT(
      rec.Take(),
      ElementsAre(kEditPdfEnteredDrawModeEventId, kEditPdfExitedDirtyEventId,
                  kEditPdfEnteredDrawModeEventId, kEditPdfExitedDirtyEventId,
                  kEditPdfEnteredDrawModeEventId, kEditPdfExitedCleanEventId));

  // Discarding a background tab emits ExitedClean when clean and ExitedDirty
  // when dirty.
  ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), 1, GURL("about:blank"),
                                     ui::PAGE_TRANSITION_TYPED));
  ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), 2, GURL("about:blank"),
                                     ui::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(2);
  content::WebContents* clean_bg_wc =
      browser()->GetTabStripModel()->GetWebContentsAt(0);
  EditPdfCujController::OnEnteredAnnotationMode(clean_bg_wc, EntryMode::kDraw);
  ASSERT_TRUE(resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                  clean_bg_wc)
                  ->DiscardTab(::mojom::LifecycleUnitDiscardReason::URGENT));
  content::WebContents* dirty_bg_wc =
      browser()->GetTabStripModel()->GetWebContentsAt(1);
  EditPdfCujController::OnEnteredAnnotationMode(dirty_bg_wc, EntryMode::kDraw);
  EditPdfCujController::OnDirtyStateChanged(dirty_bg_wc, true);
  ASSERT_TRUE(resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                  dirty_bg_wc)
                  ->DiscardTab(::mojom::LifecycleUnitDiscardReason::URGENT));
  EXPECT_THAT(
      rec.Take(),
      ElementsAre(kEditPdfEnteredDrawModeEventId, kEditPdfExitedCleanEventId,
                  kEditPdfEnteredDrawModeEventId, kEditPdfExitedDirtyEventId));
}

IN_PROC_BROWSER_TEST_F(EditPdfCujControllerBrowserTest,
                       TabCloseCrossWindowMoveAndIgnoredInputs) {
  EventRecorder rec_a(browser());

  // Null `web_contents` inputs are safe no-ops across all entry points.
  EditPdfCujController::OnEnteredAnnotationMode(nullptr, EntryMode::kDraw);
  EditPdfCujController::OnExitedAnnotationMode(nullptr);
  EditPdfCujController::OnDirtyStateChanged(nullptr, true);
  EditPdfCujController::OnEditedSaveSucceeded(nullptr);
  EditPdfCujController::OnSaveOriginalClicked(nullptr);
  EXPECT_THAT(rec_a.Take(), IsEmpty());

  // Popup and Incognito windows are ineligible.
  BrowserWindowInterface* popup =
      CreateBrowserForPopup(browser()->GetProfile());
  EventRecorder popup_rec(popup);
  content::WebContents* popup_wc =
      popup->GetTabStripModel()->GetActiveWebContents();
  EditPdfCujController::OnEnteredAnnotationMode(popup_wc, EntryMode::kDraw);
  EXPECT_EQ(EditPdfCujController::FromWebContents(popup_wc), nullptr);
  EXPECT_THAT(popup_rec.Take(), IsEmpty());
  CloseBrowserSynchronously(popup);

  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  EventRecorder incognito_rec(incognito);
  content::WebContents* incognito_wc =
      incognito->GetTabStripModel()->GetActiveWebContents();
  EditPdfCujController::OnEnteredAnnotationMode(incognito_wc, EntryMode::kDraw);
  EXPECT_EQ(EditPdfCujController::FromWebContents(incognito_wc), nullptr);
  EXPECT_THAT(incognito_rec.Take(), IsEmpty());
  CloseBrowserSynchronously(incognito);

  BrowserWindowInterface* browser_b = CreateBrowser(browser()->GetProfile());
  EventRecorder rec_b(browser_b);

  for (int i = 1; i <= 3; ++i) {
    ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), i, GURL("about:blank"),
                                       ui::PAGE_TRANSITION_TYPED));
    content::WebContents* wc =
        browser()->GetTabStripModel()->GetWebContentsAt(i);
    EditPdfCujController::OnEnteredAnnotationMode(wc, EntryMode::kDraw);
    EditPdfCujController::OnDirtyStateChanged(wc, true);
  }
  ASSERT_THAT(rec_a.Take(), ElementsAre(kEditPdfEnteredDrawModeEventId,
                                        kEditPdfEnteredDrawModeEventId,
                                        kEditPdfEnteredDrawModeEventId));

  // Move two dirty tabs from `browser()` to `browser_b`, leaving a 2-tab
  // window (`browser()`) with one active dirty tab, then close `browser()`.
  for (int i = 0; i < 2; ++i) {
    auto detached = browser()->GetTabStripModel()->DetachTabAtForInsertion(1);
    browser_b->GetTabStripModel()->InsertDetachedTabAt(
        browser_b->GetTabStripModel()->count(), std::move(detached),
        AddTabTypes::ADD_ACTIVE);
  }
  ASSERT_EQ(browser()->GetTabStripModel()->count(), 2);
  CloseBrowserSynchronously(browser());

  // Closing a dirty tab emits ExitedDirty; closing a clean tab emits
  // ExitedClean; closing the last remaining tab suppresses the exit.
  browser_b->GetTabStripModel()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_THAT(rec_b.Take(), ElementsAre(kEditPdfExitedDirtyEventId));

  content::WebContents* clean_tab =
      browser_b->GetTabStripModel()->GetWebContentsAt(0);
  EditPdfCujController::OnEnteredAnnotationMode(clean_tab, EntryMode::kDraw);
  browser_b->GetTabStripModel()->CloseWebContentsAt(
      0, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_THAT(rec_b.Take(), ElementsAre(kEditPdfEnteredDrawModeEventId,
                                        kEditPdfExitedCleanEventId));

  ASSERT_EQ(browser_b->GetTabStripModel()->count(), 1);
  browser_b->GetTabStripModel()->CloseWebContentsAt(
      0, TabCloseTypes::CLOSE_USER_GESTURE);
  ui_test_utils::WaitForBrowserToClose(browser_b);
  EXPECT_THAT(rec_a.Take(), IsEmpty());
  EXPECT_THAT(rec_b.Take(), IsEmpty());
}

}  // namespace
}  // namespace pdf
