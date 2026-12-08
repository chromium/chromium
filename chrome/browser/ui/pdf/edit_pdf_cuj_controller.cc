// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/pdf/edit_pdf_cuj_controller.h"

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_browser_utils.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace pdf {

// static
void EditPdfCujController::OnEnteredAnnotationMode(
    content::WebContents* web_contents,
    EntryMode mode) {
  if (!web_contents ||
      !base::FeatureList::IsEnabled(metrics::kCriticalUserJourneyService) ||
      !base::FeatureList::IsEnabled(metrics::kEditPdfJourney)) {
    return;
  }
  content::WebContents* const top_level =
      web_contents->GetOutermostWebContents();
  if (FromWebContents(top_level)) {
    return;
  }
  tabs::TabInterface* const tab =
      tabs::TabInterface::MaybeGetFromContents(top_level);
  BrowserWindowInterface* const browser_window =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  if (!metrics::IsEligibleBrowserForCuj(browser_window)) {
    return;
  }
  CreateForWebContents(top_level, tab);
  metrics::EmitBrowserCujEvent(browser_window,
                               mode == EntryMode::kDraw
                                   ? kEditPdfEnteredDrawModeEventId
                                   : kEditPdfEnteredTextModeEventId);
}

// static
void EditPdfCujController::OnExitedAnnotationMode(
    content::WebContents* web_contents) {
  if (auto* const controller = MaybeGetActive(web_contents);
      controller && controller->edit_state_ != EditState::kDirty) {
    controller->AbandonSession();
  }
}

// static
void EditPdfCujController::OnDirtyStateChanged(
    content::WebContents* web_contents,
    bool has_unsaved_edits) {
  if (auto* const controller = MaybeGetActive(web_contents)) {
    if (has_unsaved_edits) {
      controller->edit_state_ = EditState::kDirty;
    } else if (controller->edit_state_ == EditState::kDirty) {
      controller->edit_state_ = EditState::kClearedAfterEdit;
    }
  }
}

// static
void EditPdfCujController::OnEditedSaveSucceeded(
    content::WebContents* web_contents) {
  EndSessionIfDirty(web_contents, kEditPdfSavedEventId);
}

// static
void EditPdfCujController::OnSaveOriginalClicked(
    content::WebContents* web_contents) {
  EndSessionIfDirty(web_contents, kEditPdfExitedDirtyEventId);
}

// static
void EditPdfCujController::OnPrintSucceeded(
    content::WebContents* web_contents) {
  EndSessionIfDirty(web_contents, kEditPdfPrintedEventId);
}

EditPdfCujController::EditPdfCujController(content::WebContents* web_contents,
                                           tabs::TabInterface* tab)
    : content::WebContentsUserData<EditPdfCujController>(*web_contents),
      content::WebContentsObserver(web_contents),
      tab_will_detach_subscription_(tab->RegisterWillDetach(
          base::BindRepeating(&EditPdfCujController::OnTabWillDetach,
                              base::Unretained(this)))) {}

EditPdfCujController::~EditPdfCujController() = default;

// static
EditPdfCujController* EditPdfCujController::MaybeGetActive(
    content::WebContents* web_contents) {
  return web_contents ? FromWebContents(web_contents->GetOutermostWebContents())
                      : nullptr;
}

// static
void EditPdfCujController::EndSessionIfDirty(
    content::WebContents* web_contents,
    ui::CustomElementEventType terminal_event) {
  if (auto* const controller = MaybeGetActive(web_contents);
      controller && controller->edit_state_ == EditState::kDirty) {
    controller->EndSession(terminal_event);
  }
}

void EditPdfCujController::PrimaryPageChanged(content::Page& /*page*/) {
  AbandonSession();
}

void EditPdfCujController::AboutToBeDiscarded(
    content::WebContents* /*new_contents*/) {
  AbandonSession();
}

void EditPdfCujController::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  switch (reason) {
    case tabs::TabInterface::DetachReason::kDelete: {
      // Closing the last tab via Ctrl+W or the tab close button closes the
      // window after `WillDetach`, before `metrics::IsBrowserClosing()`
      // observes it.
      BrowserWindowInterface* const browser_window =
          tab ? tab->GetBrowserWindowInterface() : nullptr;
      if (browser_window && browser_window->GetTabStripModel() &&
          browser_window->GetTabStripModel()->count() <= 1) {
        web_contents()->RemoveUserData(UserDataKey());
        return;
      }
      AbandonSession();
      return;
    }
    case tabs::TabInterface::DetachReason::kInsertIntoOtherWindow:
      return;
  }
}

void EditPdfCujController::AbandonSession() {
  EndSession(edit_state_ == EditState::kClean ? kEditPdfExitedCleanEventId
                                              : kEditPdfExitedDirtyEventId);
}

void EditPdfCujController::EndSession(
    ui::CustomElementEventType terminal_event) {
  content::WebContents* const wc = web_contents();
  tabs::TabInterface* const tab = tabs::TabInterface::MaybeGetFromContents(wc);
  BrowserWindowInterface* const browser_window =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  // Remove before emitting so re-entrant observers see no active session.
  // Do not access `this` after `RemoveUserData`.
  wc->RemoveUserData(UserDataKey());
  metrics::EmitBrowserCujEvent(browser_window, terminal_event);
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(EditPdfCujController);

}  // namespace pdf
