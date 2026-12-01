// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_file_selector.h"

#include <utility>

#include "build/build_config.h"
#include "content/public/browser/web_contents.h"

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
#include "ui/gfx/geometry/rect.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
namespace {

// Settle delay before presenting the native file chooser so Blink's
// `DidPresentFrameAfterDismissal()` finishes tearing down any unbounded menu
// popup window on macOS and Windows.
base::TimeDelta GetPostResizeSettleDelay() {
  return omnibox::kOmniboxEverywhereUnboundedParam.Get()
             ? base::Milliseconds(100)
             : base::TimeDelta();
}

#if BUILDFLAG(IS_MAC)
// Fallback timeout when waiting on macOS for the WebUI to collapse its
// dropdown (`is-pending-context-upload`) and report updated widget bounds via
// `ResizeDueToAutoResize()` -> `OnWidgetBoundsChanged()`. If the widget was
// already at its collapsed height (so no bounds change occurs) or the renderer
// is busy, this bounds the wait before presenting `NSOpenPanel`.
constexpr base::TimeDelta kWidgetResizeTimeout = base::Milliseconds(150);
#endif  // BUILDFLAG(IS_MAC)

}  // namespace
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)

OmniboxEverywhereFileSelector::OmniboxEverywhereFileSelector(
    gfx::NativeWindow owning_window,
    base::RepeatingClosure opened_callback,
    base::RepeatingClosure closed_callback,
    base::RepeatingClosure canceled_callback)
    : OmniboxPopupFileSelector(owning_window),
      opened_callback_(std::move(opened_callback)),
      closed_callback_(std::move(closed_callback)),
      canceled_callback_(std::move(canceled_callback))
#if BUILDFLAG(IS_MAC)
      ,
      owning_window_(owning_window)
#endif
{
}

OmniboxEverywhereFileSelector::~OmniboxEverywhereFileSelector() = default;

void OmniboxEverywhereFileSelector::OpenFileUploadDialog(
    content::WebContents* web_contents,
    bool is_image,
    OmniboxEditModel* edit_model,
    std::optional<lens::ImageEncodingOptions> image_encoding_options,
    bool was_ai_mode_open) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  ResetPendingShow();
#endif

  // Cancel any previous file selection before notifying `opened_callback_` so
  // its `closed_callback_` cannot clear `Modal::kFileChooser` after the new
  // picker is marked open.
  CancelFileSelection();

  // Notify `OmniboxEverywhereUI::OnFileChooserOpened()` immediately so the
  // WebUI transitions to the collapsed Composebox state
  // (`is_pending_context_upload = true`) before the native file chooser opens.
  if (opened_callback_) {
    opened_callback_.Run();
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  pending_show_callback_ = base::BindOnce(
      &OmniboxEverywhereFileSelector::ShowFileUploadDialog,
      weak_ptr_factory_.GetWeakPtr(),
      web_contents ? web_contents->GetWeakPtr() : nullptr,
      web_contents != nullptr, is_image, std::move(image_encoding_options),
      was_ai_mode_open);
#endif

#if BUILDFLAG(IS_MAC)
  // On macOS, `SelectFileDialog` attaches `NSOpenPanel` as a window-modal sheet
  // directly to the Loomnibox `NSWindow`. Defer presenting the sheet until
  // `OnWidgetBoundsChanged()` observes the post-collapse height (plus
  // `GetPostResizeSettleDelay()` for unbounded menu dismissal) or
  // `kWidgetResizeTimeout` expires.
  gfx::NativeWindow top_window =
      web_contents && web_contents->GetTopLevelNativeWindow()
          ? web_contents->GetTopLevelNativeWindow()
          : owning_window_;
  views::Widget* widget =
      top_window ? views::Widget::GetWidgetForNativeWindow(top_window)
                 : nullptr;
  if (!widget) {
    show_timer_.Start(FROM_HERE, GetPostResizeSettleDelay(), this,
                      &OmniboxEverywhereFileSelector::RunPendingShowCallback);
    return;
  }

  initial_widget_height_ = widget->GetWindowBoundsInScreen().height();
  widget_observation_.Observe(widget);
  show_timer_.Start(FROM_HERE, kWidgetResizeTimeout, this,
                    &OmniboxEverywhereFileSelector::RunPendingShowCallback);
#elif BUILDFLAG(IS_WIN)
  show_timer_.Start(FROM_HERE, GetPostResizeSettleDelay(), this,
                    &OmniboxEverywhereFileSelector::RunPendingShowCallback);
#else
  OmniboxPopupFileSelector::OpenFileUploadDialog(
      web_contents, is_image, edit_model, std::move(image_encoding_options),
      was_ai_mode_open);
#endif
}

void OmniboxEverywhereFileSelector::FileSelectionCanceled() {
  OmniboxPopupFileSelector::FileSelectionCanceled();
  if (canceled_callback_) {
    canceled_callback_.Run();
  }
}

void OmniboxEverywhereFileSelector::Cancel() {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  const bool had_pending_show = !pending_show_callback_.is_null();
  ResetPendingShow();
#else
  const bool had_pending_show = false;
#endif
  const bool had_open_dialog = IsFileDialogOpen();
  CancelFileSelection();
  if (had_pending_show) {
    NotifyFileSelectionClosed(/*file_selected=*/false);
  }
  if ((had_pending_show || had_open_dialog) && canceled_callback_) {
    canceled_callback_.Run();
  }
}

void OmniboxEverywhereFileSelector::OnFileSelectionOpened() {
  // Intentional no-op: `opened_callback_` already ran at the start of
  // `OpenFileUploadDialog()` to collapse the Composebox before waiting for
  // widget bounds to shrink, and OmniboxEverywhere does not use the browser
  // window's LocationBar deactivation blocker.
}

void OmniboxEverywhereFileSelector::NotifyFileSelectionClosed(
    bool /*file_selected*/) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  ResetPendingShow();
#endif
  if (closed_callback_) {
    closed_callback_.Run();
  }
}

void OmniboxEverywhereFileSelector::OpenAiMode() {
  // Intentional no-op: OmniboxEverywhere transitions to its Composebox via
  // `OmniboxEverywhereUI::AddFileContext()` rather than `OmniboxEditModel`.
}

#if BUILDFLAG(IS_MAC)
void OmniboxEverywhereFileSelector::OnWidgetBoundsChanged(
    views::Widget* widget,
    const gfx::Rect& new_bounds) {
  if (new_bounds.height() != initial_widget_height_) {
    widget_observation_.Reset();
    show_timer_.Start(FROM_HERE, GetPostResizeSettleDelay(), this,
                      &OmniboxEverywhereFileSelector::RunPendingShowCallback);
  }
}

void OmniboxEverywhereFileSelector::OnWidgetDestroying(views::Widget* widget) {
  ResetPendingShow();
}
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
void OmniboxEverywhereFileSelector::ShowFileUploadDialog(
    base::WeakPtr<content::WebContents> weak_web_contents,
    bool has_web_contents,
    bool is_image,
    std::optional<lens::ImageEncodingOptions> image_encoding_options,
    bool was_ai_mode_open) {
  if (has_web_contents && !weak_web_contents) {
    return;
  }
  OmniboxPopupFileSelector::OpenFileUploadDialog(
      weak_web_contents.get(), is_image, /*edit_model=*/nullptr,
      std::move(image_encoding_options), was_ai_mode_open);
}

void OmniboxEverywhereFileSelector::RunPendingShowCallback() {
  base::OnceClosure callback = std::move(pending_show_callback_);
  ResetPendingShow();
  if (callback) {
    std::move(callback).Run();
  }
}

void OmniboxEverywhereFileSelector::ResetPendingShow() {
  show_timer_.Stop();
#if BUILDFLAG(IS_MAC)
  widget_observation_.Reset();
#endif
  pending_show_callback_.Reset();
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
