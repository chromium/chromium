// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/picture_in_picture/document_pip_contents_view.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager_uma_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/views/frame/scrim_view.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/widget/widget.h"

DocumentPipContentsView::DocumentPipContentsView(
    Profile* profile,
    std::unique_ptr<content::WebContents> child_web_contents)
    : views::WebView(profile) {
  dialog_scrim_ = AddChildView(std::make_unique<ScrimView>());
  SetOwnedWebContents(std::move(child_web_contents));
}

DocumentPipContentsView::~DocumentPipContentsView() = default;

void DocumentPipContentsView::SetDialogScrimVisible(bool visible) {
  dialog_scrim_->SetVisible(visible);
}

void DocumentPipContentsView::SetCornerRadii(
    const gfx::RoundedCornersF& radii) {
  // `radii` is in physical corner order, but NativeViewHost mirrors the radii
  // in RTL, so pre-mirror them to keep the clip aligned with the scrim layer.
  holder()->SetNativeViewCornerRadii(
      base::i18n::IsRTL()
          ? gfx::RoundedCornersF(radii.upper_right(), radii.upper_left(),
                                 radii.lower_left(), radii.lower_right())
          : radii);
  dialog_scrim_->SetRoundedCorners(radii);
}

void DocumentPipContentsView::OnBoundsChanged(
    const gfx::Rect& previous_bounds) {
  views::WebView::OnBoundsChanged(previous_bounds);
  dialog_scrim_->SetBoundsRect(GetLocalBounds());
}

void DocumentPipContentsView::PaintChildren(
    const views::PaintInfo& paint_info) {
  // Like BrowserView, request feedback again if the compositor dropped an
  // earlier request without running it. The pending callback holds the only
  // weak pointer.
  views::Widget* widget = GetWidget();
  ui::Compositor* compositor = widget ? widget->GetCompositor() : nullptr;
  if (!create_result_recorded_ && !weak_factory_.HasWeakPtrs() &&
      web_contents() && compositor) {
    compositor->RequestSuccessfulPresentationTimeForNextFrame(
        base::BindOnce(&DocumentPipContentsView::OnFirstPresentation,
                       weak_factory_.GetWeakPtr()));
  }
  views::WebView::PaintChildren(paint_info);
}

void DocumentPipContentsView::OnFirstPresentationForTesting(
    const viz::FrameTimingDetails& details) {
  OnFirstPresentation(details);
}

void DocumentPipContentsView::OnFirstPresentation(
    const viz::FrameTimingDetails& details) {
  if (create_result_recorded_ || !web_contents() ||
      web_contents()->IsBeingDestroyed() || !GetWidget() ||
      GetWidget()->IsClosed()) {
    return;
  }
  create_result_recorded_ = true;
  PictureInPictureWindowManagerUmaHelper::RecordDocumentPipCreateResult(
      PictureInPictureWindowManagerUmaHelper::DocumentPipCreateResult::
          kSuccess);
}

BEGIN_METADATA(DocumentPipContentsView)
END_METADATA
