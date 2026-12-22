// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/views/text_selection_action_bubble_presenter.h"

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/text_selection/browser/primary_selection_action.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "chrome/browser/text_selection/views/text_selection_action_bubble_view.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"

namespace text_selection {
namespace {

void ExecuteBubbleAction(base::WeakPtr<tabs::TabInterface> tab,
                         content::WeakDocumentPtr source_document,
                         ClassifiedSelection selection) {
  content::RenderFrameHost* source_rfh =
      source_document.AsRenderFrameHostIfValid();
  if (!tab || !source_rfh) {
    return;
  }
  ExecutePrimarySelectionAction(*tab, *source_rfh, selection);
}

}  // namespace

TextSelectionActionBubblePresenter::TextSelectionActionBubblePresenter() =
    default;

TextSelectionActionBubblePresenter::~TextSelectionActionBubblePresenter() =
    default;

void TextSelectionActionBubblePresenter::Show(
    tabs::TabInterface& tab,
    content::RenderFrameHost& source_frame,
    const gfx::Rect& anchor_rect_in_screen,
    const SelectionAction& primary_action,
    const ClassifiedSelection& selection) {
  Hide();

  content::WebContents* web_contents = tab.GetContents();
  if (!web_contents || web_contents->IsBeingDestroyed() ||
      anchor_rect_in_screen.IsEmpty() || primary_action.pill_label.empty()) {
    return;
  }
  content::RenderFrameHost* primary_rfh = web_contents->GetPrimaryMainFrame();
  if (!primary_rfh || !primary_rfh->IsActive() || !source_frame.IsActive() ||
      &source_frame.GetPage() != &primary_rfh->GetPage()) {
    return;
  }

  gfx::NativeWindow top_window = web_contents->GetTopLevelNativeWindow();
  gfx::NativeView parent_window =
      top_window ? platform_util::GetViewForWindow(top_window)
                 : gfx::NativeView();
  if (!parent_window) {
    return;
  }

  bubble_widget_ = TextSelectionActionBubbleView::CreateWidget(
      parent_window, anchor_rect_in_screen, web_contents->GetContainerBounds(),
      primary_action.pill_label, primary_action.accessible_name,
      base::BindOnce(&ExecuteBubbleAction, tab.GetWeakPtr(),
                     source_frame.GetWeakDocumentPtr(), selection));
  if (bubble_widget_) {
    bubble_widget_->ShowInactive();
  }
}

void TextSelectionActionBubblePresenter::Hide() {
  bubble_widget_ = views::ScopedWidget();
}

}  // namespace text_selection
