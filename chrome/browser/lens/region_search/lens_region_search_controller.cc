// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lens/region_search/lens_region_search_controller.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_macros.h"
#include "chrome/browser/image_editor/screenshot_flow.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/tab_contents/core_tab_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "components/lens/buildflags.h"
#include "components/lens/lens_entrypoints.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_metadata.mojom.h"
#include "components/lens/lens_metrics.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENABLE_LENS_DESKTOP_GOOGLE_BRANDED_FEATURES)
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/lens/lens_region_search_instructions_view.h"
#include "chrome/grit/generated_resources.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"

namespace {

views::Widget* OpenLensRegionSearchInstructions(
    BrowserWindowInterface* browser,
    base::OnceClosure close_callback,
    base::OnceClosure escape_callback,
    int text_message_id) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  CHECK(browser_view);
  // Our anchor should be the browser view's top container view. This makes sure
  // that we account for side panel width and the top container view.
  views::View* anchor = browser_view->GetContentsView();

  ChromeLayoutProvider* layout_provider = ChromeLayoutProvider::Get();
  lens::LensRegionSearchInstructionsView::LayoutParams layout_params{
      .left_margin = layout_provider->GetDistanceMetric(
          views::DistanceMetric::DISTANCE_RELATED_CONTROL_HORIZONTAL),
      .label_button_insets = layout_provider->GetInsetsMetric(
          views::InsetsMetric::INSETS_LABEL_BUTTON),
      .close_button_margin = layout_provider->GetDistanceMetric(
          views::DistanceMetric::DISTANCE_CLOSE_BUTTON_MARGIN),
      .vector_icon_size = layout_provider->GetDistanceMetric(
          views::DISTANCE_BUBBLE_HEADER_VECTOR_ICON_SIZE),
      .label_horizontal_distance = layout_provider->GetDistanceMetric(
          views::DistanceMetric::DISTANCE_RELATED_LABEL_HORIZONTAL),
      .vertical_distance = layout_provider->GetDistanceMetric(
          DISTANCE_RELATED_CONTROL_VERTICAL_SMALL)};

  return views::BubbleDialogDelegateView::CreateBubble(
      std::make_unique<lens::LensRegionSearchInstructionsView>(
          anchor, std::move(close_callback), std::move(escape_callback),
          layout_params, text_message_id));
}
}  // namespace
#endif  // BUILDFLAG(ENABLE_LENS_DESKTOP_GOOGLE_BRANDED_FEATURES)

namespace lens {

DEFINE_USER_DATA(LensRegionSearchController);

// static
LensRegionSearchController* LensRegionSearchController::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

LensRegionSearchController::LensRegionSearchController(
    ui::UnownedUserDataHost& host)
    : scoped_unowned_user_data_(host, *this) {
  weak_this_ = weak_factory_.GetWeakPtr();
}

LensRegionSearchController::~LensRegionSearchController() {
  CloseWithReason(views::Widget::ClosedReason::kLostFocus);
}

void LensRegionSearchController::Start(
    content::WebContents* web_contents,
    bool use_fullscreen_capture,
    bool is_google_default_search_provider,
    lens::AmbientSearchEntryPoint entry_point) {
  entry_point_ = entry_point;
  is_google_default_search_provider_ = is_google_default_search_provider;
  is_multi_capture_ = false;
  bounds_callback_.Reset();
  region_selection_flow_closed_callback_ = base::DoNothing();
  StartCaptureInternal(
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents),
      use_fullscreen_capture);
}

void LensRegionSearchController::StartForRegionSelection(
    content::WebContents* web_contents,
    bool is_multi_capture,
    BoundsCallback bounds_callback,
    RegionSelectionFlowClosedCallback region_selection_flow_closed_callback) {
  is_multi_capture_ = is_multi_capture;
  bounds_callback_ = std::move(bounds_callback);
  region_selection_flow_closed_callback_ =
      std::move(region_selection_flow_closed_callback);

  // Return early if web contents/browser don't exist and if capture mode is
  // already active.
  if (!web_contents || in_capture_mode_) {
    return;
  }

  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  if (!browser) {
    return;
  }
  if (BrowserWindowFullscreenController::IsLockedFullscreen(browser)) {
    return;
  }

  is_closing_ = false;
  Observe(web_contents);
  if (!screenshot_flow_) {
    screenshot_flow_ =
        std::make_unique<image_editor::ScreenshotFlow>(web_contents);
  }

  in_capture_mode_ = true;
#if BUILDFLAG(ENABLE_LENS_DESKTOP_GOOGLE_BRANDED_FEATURES)
  // Create user education bubble anchored to the toolbar container.
  bubble_widget_ = OpenLensRegionSearchInstructions(
      browser, base::BindOnce(&LensRegionSearchController::Close, weak_this_),
      base::BindOnce(&LensRegionSearchController::Escape, weak_this_),
      IDS_CAPTURE_REGION_BUBBLE_TEXT);
  base::WeakPtr<LensRegionSearchController> weak_this = weak_this_;
  bubble_widget_->Show();
  // `Show()` may synchronously close the observed WebContents or browser,
  // destroying `this` or cancelling capture and resetting `screenshot_flow_`.
  if (!weak_this) {
    return;
  }
  if (!in_capture_mode_ || !screenshot_flow_) {
    HandleCaptureFailure();
    return;
  }
#endif
  screenshot_flow_->StartForRegionSelection(base::BindOnce(
      &LensRegionSearchController::OnRegionSelectionCompleted, weak_this_));
}

void LensRegionSearchController::RecordCaptureResult(
    lens::LensRegionSearchCaptureResult result) {
  UMA_HISTOGRAM_ENUMERATION(lens::kLensRegionSearchCaptureResultHistogramName,
                            result);
}

void LensRegionSearchController::StartCaptureInternal(
    BrowserWindowInterface* browser,
    bool use_fullscreen_capture) {
  if (!browser) {
    return;
  }
  if (BrowserWindowFullscreenController::IsLockedFullscreen(browser)) {
    return;
  }
  content::WebContents* web_contents =
      browser->GetTabStripModel()->GetActiveWebContents();
  // Return early if web contents/browser don't exist and if capture mode is
  // already active.
  if (!web_contents || in_capture_mode_) {
    return;
  }

  is_closing_ = false;
  Observe(web_contents);
  if (!screenshot_flow_) {
    screenshot_flow_ =
        std::make_unique<image_editor::ScreenshotFlow>(web_contents);
  }

  auto callback = base::BindOnce(
      &LensRegionSearchController::OnCaptureCompleted, weak_this_);
  in_capture_mode_ = true;
  if (use_fullscreen_capture) {
    screenshot_flow_->StartFullscreenCapture(std::move(callback));
  } else {
#if BUILDFLAG(ENABLE_LENS_DESKTOP_GOOGLE_BRANDED_FEATURES)
    // Create user education bubble anchored to the toolbar container.
    // This is only done for non-fulllscreen capture.
    bubble_widget_ = OpenLensRegionSearchInstructions(
        browser, base::BindOnce(&LensRegionSearchController::Close, weak_this_),
        base::BindOnce(&LensRegionSearchController::Escape, weak_this_),
        IDS_LENS_REGION_SEARCH_BUBBLE_TEXT);
    base::WeakPtr<LensRegionSearchController> weak_this = weak_this_;
    bubble_widget_->Show();
    // `Show()` may synchronously close the observed WebContents or browser,
    // destroying `this` or cancelling capture and resetting `screenshot_flow_`.
    if (!weak_this || !in_capture_mode_ || !screenshot_flow_) {
      return;
    }
#endif
    screenshot_flow_->Start(std::move(callback));
  }
}

void LensRegionSearchController::OnCaptureCompleted(
    const image_editor::ScreenshotCaptureResult& result) {
  if (!is_multi_capture_) {
    // Close all open UI overlays and bubbles.
    CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  }

  image_editor::ScreenshotCaptureResultCode code = result.result_code;
  if (code == image_editor::ScreenshotCaptureResultCode::USER_NAVIGATED_EXIT ||
      code == image_editor::ScreenshotCaptureResultCode::USER_ESCAPE_EXIT) {
    RecordCaptureResult(
        code == image_editor::ScreenshotCaptureResultCode::USER_NAVIGATED_EXIT
            ? lens::LensRegionSearchCaptureResult::USER_NAVIGATED_FROM_CAPTURE
            : lens::LensRegionSearchCaptureResult::USER_EXITED_CAPTURE_ESCAPE);
    HandleCaptureFailure();
    return;
  }

  const gfx::Image& image = result.image;
  if (image.IsEmpty()) {
    RecordCaptureResult(
        lens::LensRegionSearchCaptureResult::ERROR_CAPTURING_REGION);
    HandleCaptureFailure();
    return;
  }

  // If the capture was successful, proceed with the region search flow.
  HandleCaptureSuccessForSearch(image);
}

void LensRegionSearchController::OnRegionSelectionCompleted(
    const image_editor::RegionSelectionResult& result) {
  if (!is_multi_capture_) {
    // Close all open UI overlays and bubbles.
    CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  }

  image_editor::ScreenshotCaptureResultCode code = result.result_code;
  if (code == image_editor::ScreenshotCaptureResultCode::USER_NAVIGATED_EXIT ||
      code == image_editor::ScreenshotCaptureResultCode::USER_ESCAPE_EXIT) {
    RecordCaptureResult(
        code == image_editor::ScreenshotCaptureResultCode::USER_NAVIGATED_EXIT
            ? lens::LensRegionSearchCaptureResult::USER_NAVIGATED_FROM_CAPTURE
            : lens::LensRegionSearchCaptureResult::USER_EXITED_CAPTURE_ESCAPE);
    HandleCaptureFailure();
    return;
  }

  if (result.selected_rect.IsEmpty()) {
    RecordCaptureResult(
        lens::LensRegionSearchCaptureResult::ERROR_CAPTURING_REGION);
    HandleCaptureFailure();
    return;
  }

  bounds_callback_.Run(result.selected_rect);
  RecordCaptureResult(lens::LensRegionSearchCaptureResult::SUCCESS);

  if (is_multi_capture_) {
    // Re-start capture flow for another region.
    screenshot_flow_->StartForRegionSelection(base::BindOnce(
        &LensRegionSearchController::OnRegionSelectionCompleted, weak_this_));
  }
}

void LensRegionSearchController::HandleCaptureSuccessForSearch(
    const gfx::Image& image) {
  auto* core_tab_helper = CoreTabHelper::FromWebContents(web_contents());
  if (!core_tab_helper) {
    RecordCaptureResult(
        lens::LensRegionSearchCaptureResult::FAILED_TO_OPEN_TAB);
    return;
  }

  lens::RecordAmbientSearchQuery(entry_point_);

  if (is_google_default_search_provider_) {
    lens::EntryPoint lens_entry_point =
        lens::EntryPoint::CHROME_REGION_SEARCH_MENU_ITEM;
    switch (entry_point_) {
      case lens::AmbientSearchEntryPoint::
          LENS_OVERLAY_LOCATION_BAR_ACCESSIBILITY_FALLBACK:
        if (!lens::features::IsLensOverlayKeyboardSelectionEnabled()) {
          lens_entry_point = lens::EntryPoint::CHROME_LENS_OVERLAY_LOCATION_BAR;
        }
        break;
      default:
        // The other possible values of `entry_point_` should not be possible
        // and are considered invalid.
        break;
    }
    core_tab_helper->SearchWithLens(image, lens_entry_point);
  } else {
    core_tab_helper->SearchByImage(image);
  }

  RecordCaptureResult(lens::LensRegionSearchCaptureResult::SUCCESS);
}

void LensRegionSearchController::HandleCaptureFailure() {
  if (region_selection_flow_closed_callback_) {
    std::move(region_selection_flow_closed_callback_).Run();
  }
}

void LensRegionSearchController::WebContentsDestroyed() {
  CloseWithReason(views::Widget::ClosedReason::kLostFocus);
}

void LensRegionSearchController::OnVisibilityChanged(
    content::Visibility visibility) {
  if (in_capture_mode_ && visibility == content::Visibility::HIDDEN) {
    RecordCaptureResult(
        lens::LensRegionSearchCaptureResult::USER_NAVIGATED_FROM_CAPTURE);
    CloseWithReason(views::Widget::ClosedReason::kLostFocus);
  }
}

void LensRegionSearchController::Close() {
  CloseWithReason(views::Widget::ClosedReason::kCloseButtonClicked);
  if (region_selection_flow_closed_callback_) {
    std::move(region_selection_flow_closed_callback_).Run();
    return;
  }
  // Record a capture result when the instructional bubble is responsible for
  // exiting out of the capture mode.
  RecordCaptureResult(
      LensRegionSearchCaptureResult::USER_EXITED_CAPTURE_CLOSE_BUTTON);
}

void LensRegionSearchController::Escape() {
  CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
  if (region_selection_flow_closed_callback_) {
    std::move(region_selection_flow_closed_callback_).Run();
    return;
  }
  // Record a capture result when the instructional bubble is responsible for
  // exiting out of the capture mode.
  RecordCaptureResult(
      LensRegionSearchCaptureResult::USER_EXITED_CAPTURE_ESCAPE);
}

void LensRegionSearchController::CloseWithReason(
    views::Widget::ClosedReason reason) {
  // Use is_closing_ to prevent re-entrancy. This can be called from
  // OnRegionSelectionCompleted(), which is itself called when the screenshot
  // flow is cancelled via CancelCapture() in this method.
  if (is_closing_) {
    return;
  }
  if (!in_capture_mode_ && !bubble_widget_ && !screenshot_flow_) {
    return;
  }
  is_closing_ = true;

  in_capture_mode_ = false;
  if (bubble_widget_) {
    std::exchange(bubble_widget_, nullptr)->CloseWithReason(reason);
  }
  if (screenshot_flow_) {
    screenshot_flow_->CancelCapture();
    screenshot_flow_.reset();
  }
}

bool LensRegionSearchController::IsOverlayUIVisibleForTesting() {
  if (!bubble_widget_ || !screenshot_flow_) {
    return false;
  }
  return bubble_widget_->IsVisible() && screenshot_flow_->IsCaptureModeActive();
}

bool LensRegionSearchController::IsCaptureModeActiveForTesting() const {
  return in_capture_mode_ && screenshot_flow_ &&
         screenshot_flow_->IsCaptureModeActive();
}

void LensRegionSearchController::SetEntryPointForTesting(
    lens::AmbientSearchEntryPoint entry_point) {
  entry_point_ = entry_point;
}

void LensRegionSearchController::SetWebContentsForTesting(
    content::WebContents* web_contents) {
  Observe(web_contents);
}

}  // namespace lens
