// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_WIDGET_GLIC_VIEW_H_
#define CHROME_BROWSER_GLIC_WIDGET_GLIC_VIEW_H_

#include <optional>

#include "base/functional/callback.h"
#include "build/build_config.h"
#include "chrome/browser/glic/widget/glic_loading_placeholder_controller.h"
#include "chrome/browser/glic/widget/glic_loading_placeholder_view.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "printing/buildflags/buildflags.h"
#include "third_party/skia/include/core/SkRegion.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/widget/unique_widget_ptr.h"

class Profile;

namespace url {
class Origin;
}  // namespace url

namespace glic {

class GlicView : public views::WebView,
                 public pwc::PrivilegedWebContents::EmbedderDelegate {
  METADATA_HEADER(GlicView, views::WebView)

 public:
  GlicView(Profile* profile,
           const gfx::Size& initial_size,
           base::WeakPtr<ui::AcceleratorTarget> accelerator_delegate);
  GlicView(const GlicView&) = delete;
  GlicView& operator=(const GlicView&) = delete;
  ~GlicView() override;

  using ZoomCallback = base::RepeatingCallback<void(bool /*zoom_in*/)>;
  void SetZoomChangedCallback(ZoomCallback callback) {
    zoom_changed_callback_ = std::move(callback);
  }

  using AutoResizeCallback = base::RepeatingCallback<void(const gfx::Size&)>;
  void SetAutoResizeCallback(AutoResizeCallback callback) {
    auto_resize_callback_ = std::move(callback);
    last_auto_resize_size_.reset();
  }

  void EnableAutoResize(const gfx::Size& min_size, const gfx::Size& max_size);
  void DisableAutoResize();
  bool auto_resize_enabled() const { return auto_resize_enabled_; }

  // content::WebContentsDelegate and
  // pwc::PrivilegedWebContents::EmbedderDelegate:
  bool HandleKeyboardEvent(content::WebContents* source,
                           const input::NativeWebKeyboardEvent& event) override;
  void ContentsZoomChange(bool zoom_in) override;
  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback) override;
  bool CheckMediaAccessPermission(content::RenderFrameHost* render_frame_host,
                                  const url::Origin& security_origin,
                                  blink::mojom::MediaStreamType type) override;
  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override;
  bool CanDragEnter(content::WebContents* source,
                    const content::DropData& data,
                    blink::DragOperationsMask operations_allowed) override;
  void DraggableRegionsChanged(
      const std::vector<blink::mojom::DraggableRegionPtr>& regions,
      content::WebContents* contents) override;
  void ResizeDueToAutoResize(content::WebContents* source,
                             const gfx::Size& new_size) override;
  bool HandleWindowCreation(content::RenderFrameHost* opener,
                            const GURL& target_url,
                            ui::mojom::WindowOpenDisposition disposition,
                            const blink::mojom::WindowFeatures& features,
                            bool user_gesture,
                            const url::Origin& initiator_origin) override;

  // views::WebView:
  void SetWebContents(content::WebContents* web_contents) override;
  void RenderFrameCreated(content::RenderFrameHost* render_frame_host) override;
  void RenderFrameHostChanged(content::RenderFrameHost* old_host,
                              content::RenderFrameHost* new_host) override;

  // views::View:
  void RequestFocus() override;
  FocusBehavior GetFocusBehavior() const override;
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;
  void OnThemeChanged() override;

  // Sets a callback run whenever this view's size changes, whether or not a
  // WebContents is attached.
  void SetSizeChangedCallback(base::RepeatingClosure callback) {
    size_changed_callback_ = std::move(callback);
  }

  bool IsPointWithinDraggableRegion(const gfx::Point& point);

  // Updates this view's (and, if applicable, its widget's) background color.
  void UpdateBackgroundColor();

  void SetBackgroundRoundedCorners(const gfx::RoundedCornersF& radii);
  const gfx::RoundedCornersF& background_rounded_corners() const {
    return background_radii_;
  }

  void ConfigureLoadingPlaceholder(GlicLoadingPlaceholderView::Mode mode,
                                   base::RepeatingClosure close_callback,
                                   base::RepeatingClosure interaction_callback);
  void SetShowingLoadingPlaceholder(bool showing);
  bool IsShowingLoadingPlaceholder() const;
  bool HasFocusInHierarchy() const;
  GlicLoadingPlaceholderView* loading_placeholder_view_for_testing();

  bool AcceleratorPressed(const ui::Accelerator& accelerator) override;

  base::WeakPtr<GlicView> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  // Informs web_contents() of this view's contents size.
  void UpdateWebContentsSize();
  bool IsAutoResizeActiveForWebContents() const;
  void ApplyAutoResizeToRenderWidgetHostView();
  void DisableAutoResizeOnRenderWidgetHostView(
      content::WebContents* target_web_contents);

  base::WeakPtr<ui::AcceleratorTarget> accelerator_delegate_;
  gfx::RoundedCornersF background_radii_;
  GlicLoadingPlaceholderController loading_placeholder_controller_{this};

  // Defines the region of the view from which it can be dragged.
  SkRegion draggable_region_;

  ZoomCallback zoom_changed_callback_;
  base::RepeatingClosure size_changed_callback_;
  bool auto_resize_enabled_ = false;
  gfx::Size auto_resize_min_size_;
  gfx::Size auto_resize_max_size_;
  std::optional<gfx::Size> last_auto_resize_size_;
  AutoResizeCallback auto_resize_callback_;
#if BUILDFLAG(ENABLE_PRINTING) && !BUILDFLAG(IS_ANDROID)
  // Mirrors `views::UnhandledKeyboardEventHandler::ignore_next_char_event_`:
  // consuming `kRawKeyDown`/`kKeyDown` in `HandleKeyboardEvent()` bypasses
  // `WebView::HandleKeyboardEvent()`, so the paired `kChar` event must also be
  // swallowed to keep it from falling through to native/menu accelerators.
  bool ignore_next_char_event_ = false;
#endif  // BUILDFLAG(ENABLE_PRINTING) && !BUILDFLAG(IS_ANDROID)
  base::WeakPtrFactory<GlicView> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_WIDGET_GLIC_VIEW_H_
