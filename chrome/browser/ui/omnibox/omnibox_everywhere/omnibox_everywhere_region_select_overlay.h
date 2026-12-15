// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_REGION_SELECT_OVERLAY_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_REGION_SELECT_OVERLAY_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_provider_key.h"
#include "ui/display/display.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/widget/widget.h"

namespace views {
class View;
}  // namespace views

namespace omnibox_everywhere {

class RegionSelectAccessView;
class RegionSelectOverlayView;

// Manages frameless fullscreen overlay widgets displaying desktop screenshots
// for region selection across all connected displays.
class OmniboxEverywhereRegionSelectOverlay {
 public:
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kCloseButtonElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kShareScreenButtonElementId);

  using RegionCaptureSource = OmniboxEverywhereService::RegionCaptureSource;
  using RegionSelectDisplaysParams =
      OmniboxEverywhereService::RegionSelectDisplaysParams;
  using RegionSelectDisplaysResult =
      OmniboxEverywhereService::RegionSelectDisplaysResult;
  using RegionSelectDisplaysCallback =
      OmniboxEverywhereService::RegionSelectDisplaysCallback;
  using CompleteCallback =
      base::OnceCallback<void(const SkBitmap& result_bitmap)>;

  static std::unique_ptr<OmniboxEverywhereRegionSelectOverlay> Create(
      const SkBitmap& screenshot,
      const RegionCaptureSource& source,
      CompleteCallback callback,
      gfx::NativeWindow context = gfx::NativeWindow());

  // Like `Create()`, but takes one screenshot per display rather than one
  // screenshot that spans the displays. Shows a widget on every connected
  // display that has a non-empty screenshot, and ignores entries for displays
  // that are not connected. The underlying pixels of each used bitmap are
  // marked immutable. A selection cannot extend beyond the display it starts
  // on, so the result is always cropped from a single screenshot.
  //
  // When at least one connected display has a screenshot, also shows a dimmed
  // share-prompt widget with a top toast on each connected display without a
  // non-empty screenshot. Clicking its button closes all widgets and finishes
  // with `Outcome::kShareDisplayRequested`. `access_toast_icon` is displayed as
  // the leading icon of the access toast (falling back to the monochrome search
  // icon when empty). `color_mode_override`, when set, overrides the OS color
  // scheme on access widgets (e.g., to match Chrome's appearance setting).
  static std::unique_ptr<OmniboxEverywhereRegionSelectOverlay>
  CreateForDisplays(const RegionSelectDisplaysParams& params,
                    RegionSelectDisplaysCallback callback,
                    gfx::NativeWindow context = gfx::NativeWindow(),
                    const ui::ImageModel& access_toast_icon = ui::ImageModel(),
                    std::optional<ui::ColorProviderKey::ColorMode>
                        color_mode_override = std::nullopt);

  OmniboxEverywhereRegionSelectOverlay(
      const OmniboxEverywhereRegionSelectOverlay&) = delete;
  OmniboxEverywhereRegionSelectOverlay& operator=(
      const OmniboxEverywhereRegionSelectOverlay&) = delete;
  ~OmniboxEverywhereRegionSelectOverlay();

  // Returns the active / primary widget containing the cursor, or the first
  // widget if the cursor is outside all overlay widgets. For testing only.
  views::Widget* GetActiveWidgetForTesting();
  const views::Widget* GetActiveWidgetForTesting() const;

  // The widgets that show a screenshot.
  const std::vector<std::unique_ptr<views::Widget>>& widgets_for_testing()
      const {
    return widgets_;
  }

  // The widgets on the displays that have to be shared first.
  const std::vector<std::unique_ptr<views::Widget>>&
  access_widgets_for_testing() const {
    return access_widgets_;
  }

  // Returns the sliced bitmap displayed on the widget at `widget_index` for
  // testing.
  const SkBitmap& GetBitmapForWidgetForTesting(size_t widget_index) const;

 private:
  class OverlayFocusTraversable;
  friend class RegionSelectAccessView;
  friend class RegionSelectOverlayView;

  struct DisplaySliceInfo {
    display::Display display;
    // The screenshot that shows `display`. Slices share one screenshot when it
    // spans several displays.
    SkBitmap screenshot;
    // The part of `screenshot` that shows `display`, in pixels.
    gfx::Rect sub_rect_in_screenshot;
  };

  OmniboxEverywhereRegionSelectOverlay(RegionSelectDisplaysCallback callback,
                                       bool confine_selection_to_display);

  // Set as close callback on every overlay widget via
  // Widget::MakeCloseSynchronous(). Runs synchronously when a widget is closed
  // by anything other than the overlay itself (Close()/CloseWithReason(),
  // CloseNow(), or the platform destroying the native window) and cancels the
  // whole selection in unison.
  void OnWidgetCloseRequested(views::Widget::ClosedReason reason);

  // Drag coordination methods called by RegionSelectOverlayView:
  void OnDragStarted();
  void OnDragUpdated(int64_t source_display_id,
                     const gfx::Rect& global_selection_rect);
  void OnDragCompleted(int64_t source_display_id,
                       const gfx::Rect& global_selection_rect);
  void OnDragCancelled();
  bool confine_selection_to_display() const {
    return confine_selection_to_display_;
  }

  void Initialize(const SkBitmap& screenshot,
                  const RegionCaptureSource& source,
                  gfx::NativeWindow context);
  void InitializeForDisplays(
      const RegionSelectDisplaysParams& params,
      gfx::NativeWindow context,
      const ui::ImageModel& access_toast_icon,
      std::optional<ui::ColorProviderKey::ColorMode> color_mode_override);

  // Posts `Finish({})` so cancellation runs asynchronously.
  void PostEmptyFinish();

  // Populates `widgets_` with one fullscreen overlay widget per entry in
  // `display_slices_`, shows them, and activates the widget nearest the cursor.
  // Requires `display_slices_` to be non-empty.
  void CreateWidgets(gfx::NativeWindow context);

  // Populates `access_widgets_` with one fullscreen widget per entry in
  // `displays` and shows them without activating them.
  void CreateAccessWidgets(
      const std::vector<display::Display>& displays,
      gfx::NativeWindow context,
      const ui::ImageModel& access_toast_icon,
      std::optional<ui::ColorProviderKey::ColorMode> color_mode_override);

  // Creates a fullscreen overlay widget on `display` that shows
  // `contents_view`.
  std::unique_ptr<views::Widget> CreateWidgetForDisplay(
      const display::Display& display,
      std::unique_ptr<views::View> contents_view,
      gfx::NativeWindow context,
      std::optional<ui::ColorProviderKey::ColorMode> color_mode_override =
          std::nullopt);

  void Finish(const RegionSelectDisplaysResult& result);
  // Called when the user clicks the button of an access widget. Closes every
  // widget and finishes with `Outcome::kShareDisplayRequested`.
  void OnShareDisplayRequested();
  void ResetWidgets();
  // Returns `global_selection_rect` clipped to the display with
  // `source_display_id` if selections are confined to the display they start
  // on. Returns it unchanged otherwise.
  gfx::Rect MaybeConfineSelection(int64_t source_display_id,
                                  const gfx::Rect& global_selection_rect) const;
  SkBitmap CropGlobalSelection(int64_t source_display_id,
                               const gfx::Rect& global_selection_rect) const;
  size_t GetActiveWidgetIndex() const;

  RegionSelectDisplaysCallback callback_;
  // Whether a selection is limited to the display that it starts on.
  const bool confine_selection_to_display_;
  std::vector<DisplaySliceInfo> display_slices_;
  // Links `widgets_` and `access_widgets_` into a single Tab cycle via
  // `Widget::SetFocusTraversableParent()`. Declared before the widget vectors
  // so it outlives them during teardown.
  std::unique_ptr<OverlayFocusTraversable> focus_traversable_;
  // The widgets that show a screenshot, in the order of `display_slices_`.
  std::vector<std::unique_ptr<views::Widget>> widgets_;
  // The widgets on the displays that have to be shared first.
  std::vector<std::unique_ptr<views::Widget>> access_widgets_;
  base::WeakPtrFactory<OmniboxEverywhereRegionSelectOverlay> weak_factory_{
      this};
};

}  // namespace omnibox_everywhere

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_REGION_SELECT_OVERLAY_H_
