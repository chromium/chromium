// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_PDF_EDIT_PDF_CUJ_CONTROLLER_H_
#define CHROME_BROWSER_UI_PDF_EDIT_PDF_CUJ_CONTROLLER_H_

#include "base/callback_list.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "ui/base/interaction/element_tracker.h"

namespace content {
class Page;
class WebContents;
}  // namespace content

namespace pdf {

// Lazy per-tab controller for an active Edit PDF Critical User Journey on a
// full-page PDF tab (callers exclude embedded PDFs). Self-removes from
// `WebContents` user data on completion or exit. Events emit on the tab's
// current host window, so post-entry journey steps must use
// `ui::InteractionSequence::ContextMode::kAny`.
class EditPdfCujController
    : public content::WebContentsUserData<EditPdfCujController>,
      public content::WebContentsObserver {
 public:
  enum class EntryMode { kDraw, kText };

  EditPdfCujController(const EditPdfCujController&) = delete;
  EditPdfCujController& operator=(const EditPdfCujController&) = delete;
  ~EditPdfCujController() override;

  // All static entry points accept null `web_contents` (no-op) and normalize
  // to the outermost `WebContents`.
  static void OnEnteredAnnotationMode(content::WebContents* web_contents,
                                      EntryMode mode);
  static void OnExitedAnnotationMode(content::WebContents* web_contents);
  static void OnDirtyStateChanged(content::WebContents* web_contents,
                                  bool has_unsaved_edits);
  static void OnEditedSaveSucceeded(content::WebContents* web_contents);
  static void OnSaveOriginalClicked(content::WebContents* web_contents);
  static void OnPrintSucceeded(content::WebContents* web_contents);

 private:
  friend content::WebContentsUserData<EditPdfCujController>;

  enum class EditState { kClean, kDirty, kClearedAfterEdit };

  EditPdfCujController(content::WebContents* web_contents,
                       tabs::TabInterface* tab);

  static EditPdfCujController* MaybeGetActive(
      content::WebContents* web_contents);
  static void EndSessionIfDirty(content::WebContents* web_contents,
                                ui::CustomElementEventType terminal_event);

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;
  void AboutToBeDiscarded(content::WebContents* new_contents) override;

  void OnTabWillDetach(tabs::TabInterface* tab,
                       tabs::TabInterface::DetachReason reason);
  void AbandonSession();
  void EndSession(ui::CustomElementEventType terminal_event);

  EditState edit_state_ = EditState::kClean;
  base::CallbackListSubscription tab_will_detach_subscription_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace pdf

#endif  // CHROME_BROWSER_UI_PDF_EDIT_PDF_CUJ_CONTROLLER_H_
