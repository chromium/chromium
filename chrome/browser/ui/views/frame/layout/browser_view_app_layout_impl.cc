// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/layout/browser_view_app_layout_impl.h"

#include <algorithm>
#include <utility>

#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "build/build_config.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/layout/browser_view_layout_delegate.h"
#include "chrome/browser/ui/views/frame/layout/browser_view_layout_impl.h"
#include "chrome/browser/ui/views/frame/layout/browser_view_layout_params.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/infobars/infobar_container_view.h"
#include "chrome/browser/ui/views/web_apps/frame_toolbar/web_app_frame_toolbar_view.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/text_constants.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/layout_types.h"

namespace {

// Ensure that the title isn't too close to the edge of the window. The logic
// for this may vary by platform. Only adjusts the region if it's closer to the
// edge than allowed.
void MaybeAdjustTitleRegionForWindowEdge(gfx::Rect& title_region,
                                         const BrowserLayoutParams& params,
                                         views::LayoutAlignment alignment) {
  // The minimum distance from the visual edge of the window.
  int from_edge = 0;
  // The minimum distance from the content of the exclusion area.
  int from_exclusion = 0;

  if (alignment == views::LayoutAlignment::kCenter) {
    // On Mac, this is determined by a constant percentage of window width.
    from_edge = base::ClampRound(params.visual_client_area.width() * 0.1);
  } else {
    // Match native Windows 10 UWP apps that don't have window icons.
    // TODO(crbug.com/40890502): Avoid hardcoding sizes like this.
    from_edge = 11;
    // This provides spacing next to the caption button or app icon even if
    // there is none
    from_exclusion = 5;
  }

  int min_x = std::max(
      title_region.x(),
      params.visual_client_area.x() +
          std::max(from_edge,
                   base::ClampRound(params.leading_exclusion.content.width()) +
                       from_exclusion));
  int max_x = std::min(
      title_region.right(),
      params.visual_client_area.right() -
          std::max(from_edge,
                   base::ClampRound(params.trailing_exclusion.content.width()) +
                       from_exclusion));
  title_region.SetHorizontalBounds(min_x, max_x);
}

// Gets a rectangle between the leading and trailing exclusion areas of
// `params`.
gfx::Rect GetBoundsBetweenExclusionZones(const BrowserLayoutParams& params) {
  const auto leading_size = params.leading_exclusion.ContentWithPadding();
  const auto trailing_size = params.trailing_exclusion.ContentWithPadding();
  const int height =
      base::ClampCeil(std::max(leading_size.height(), trailing_size.height()));
  const int leading = base::ClampCeil(leading_size.width());
  const int trailing = base::ClampCeil(trailing_size.width());
  return gfx::Rect(
      params.visual_client_area.x() + leading, params.visual_client_area.y(),
      params.visual_client_area.width() - (leading + trailing), height);
}

}  // namespace

BrowserViewAppLayoutImpl::BrowserViewAppLayoutImpl(
    std::unique_ptr<BrowserViewLayoutDelegate> delegate,
    BrowserViewLayoutViews views,
    bool is_web_app)
    : BrowserViewLayoutImpl(std::move(delegate), std::move(views)),
      is_web_app_(is_web_app) {}

BrowserViewAppLayoutImpl::~BrowserViewAppLayoutImpl() = default;

views::SizeBounds BrowserViewAppLayoutImpl::GetAvailableSize(
    const views::View* host,
    const views::View* view) const {
  if (view == views().web_app_frame_toolbar &&
      web_app_frame_toolbar_available_size_) {
    return views::SizeBounds(*web_app_frame_toolbar_available_size_);
  }
  return BrowserViewLayoutImpl::GetAvailableSize(host, view);
}

gfx::Size BrowserViewAppLayoutImpl::GetMinimumSize(
    const views::View* host) const {
  // The minimum size of a window is unrestricted for a unframed mode app.
  if (delegate().GetUnframedModeEnabled()) {
    return gfx::Size(1, 1);
  }

  const auto layout =
      delegate().GetBrowserLayoutParams(/*use_browser_bounds=*/false);
  const int exclusion_width =
      base::ClampCeil(layout.leading_exclusion.ContentWithPadding().width() +
                      layout.trailing_exclusion.ContentWithPadding().width());

  const gfx::Size title_size =
      views().web_app_window_title && views().web_app_window_title->GetVisible()
          ? views().web_app_window_title->GetMinimumSize()
          : gfx::Size();
  const gfx::Size web_app_toolbar_size =
      views().web_app_frame_toolbar &&
              views().web_app_frame_toolbar->GetVisible()
          ? views().web_app_frame_toolbar->GetMinimumSize()
          : gfx::Size();
  const gfx::Size tabstrip_size =
      views().horizontal_tab_strip_region_view &&
              views().horizontal_tab_strip_region_view->GetVisible()
          ? views().horizontal_tab_strip_region_view->GetMinimumSize()
          : gfx::Size();
  const gfx::Size infobar_container_size =
      views().infobar_container->GetMinimumSize();
  gfx::Size contents_size = views().multi_contents_view->GetMinimumSize();

  // For full PWAs, there is a minimum content width.
  if (is_web_app_) {
    contents_size.SetToMax(gfx::Size(kMainBrowserContentsMinimumWidth, 1));
  }

  const int width =
      std::max({exclusion_width + web_app_toolbar_size.width() +
                    std::max(tabstrip_size.width(), title_size.width()),
                infobar_container_size.width(), contents_size.width()});
  const int height =
      std::max({title_size.height(), web_app_toolbar_size.height(),
                tabstrip_size.height()}) +
      infobar_container_size.height() + contents_size.height();
  return gfx::Size(width, height);
}

BrowserViewAppLayoutImpl::ProposedLayout
BrowserViewAppLayoutImpl::CalculateProposedLayout(
    const BrowserLayoutParams& browser_params) const {
  ProposedLayout layout;

  // The window scrim covers the entire browser view.
  if (views().window_scrim) {
    layout.AddChild(views().window_scrim, browser_params.visual_client_area);
  }

  BrowserLayoutParams params = browser_params;

  // Maybe lay out the titlebar.
  if (IsParentedTo(views().web_app_frame_toolbar, views().browser_view)) {
    CalculateTitlebarLayout(layout, params);
  }

  // Lay out the top container if it's in the browser (even if it's empty).
  // This is required for certain things like hit-testing.
  if (IsParentedTo(views().top_container, views().browser_view)) {
    auto& top_container_layout =
        layout.AddChild(views().top_container, gfx::Rect());
    const gfx::Rect top_container_local_bounds = CalculateTopContainerLayout(
        top_container_layout,
        params.InLocalCoordinates(params.visual_client_area),
        /*needs_exclusion=*/false);
    top_container_layout.bounds =
        GetTopContainerBoundsInParent(top_container_local_bounds, params);
    // In cases where the top container is nonzero size, need to move everything
    // else down.
    params.SetTop(std::max(params.visual_client_area.y(),
                           top_container_layout.bounds.bottom()));
  }

  // Lay out infobar container if present.
  if (IsParentedTo(views().infobar_container, views().browser_view)) {
    gfx::Rect infobar_bounds;
    const bool infobar_visible = delegate().IsInfobarVisible();
    if (infobar_visible) {
      infobar_bounds = gfx::Rect(
          params.visual_client_area.x(),
          // Infobar needs to get down out of the way of immersive mode elements
          // in some cases.
          params.visual_client_area.y() + delegate().GetExtraInfobarOffset(),
          params.visual_client_area.width(),
          // This returns zero for empty infobar.
          views().infobar_container->GetPreferredSize().height());
      params.SetTop(infobar_bounds.bottom());
    }
    layout.AddChild(views().infobar_container, infobar_bounds, infobar_visible);
  }

  // Lay out contents container.
  CHECK(IsParentedToAndVisible(views().multi_contents_view,
                               views().browser_view));
  gfx::Rect contents_bounds = params.visual_client_area;
  contents_bounds.set_height(std::max(contents_bounds.height(), 1));
  layout.AddChild(views().multi_contents_view, contents_bounds);

  // If certain views were not laid out, make sure they're hidden to avoid
  // visual artifacts.
  if (delegate().ShouldLayoutTabStrip() &&
      IsParentedTo(views().horizontal_tab_strip_region_view,
                   views().browser_view)) {
    layout.HideViewIfNotPresent(views().horizontal_tab_strip_region_view);
  }

  return layout;
}

gfx::Rect BrowserViewAppLayoutImpl::CalculateTopContainerLayout(
    ProposedLayout& layout,
    BrowserLayoutParams params,
    bool needs_exclusion) const {
  const int original_top = params.visual_client_area.y();

  if (IsParentedTo(views().web_app_frame_toolbar, views().top_container)) {
    CalculateTitlebarLayout(layout, params);
  } else if (!views().web_app_frame_toolbar) {
#if !BUILDFLAG(IS_MAC)
    // If there's no toolbar at all, still have to make room for the titlebar.
    // Note that on Mac, the titlebar area is native, so it is not counted in
    // the client area and no adjustment is necessary.
    params.SetTop(GetBoundsBetweenExclusionZones(params).bottom());
#endif
  }

  // Lay out the standard toolbar if present. This is used in tab fullscreen
  // when custom tabs are present.
  if (IsParentedTo(views().toolbar, views().top_container)) {
    const bool show_toolbar = delegate().IsToolbarVisible();
    gfx::Rect toolbar_bounds(params.visual_client_area.origin(), gfx::Size());
    if (show_toolbar) {
      toolbar_bounds.set_width(params.visual_client_area.width());
      toolbar_bounds.set_height(views().toolbar->GetPreferredSize().height());
    }
    layout.AddChild(views().toolbar, toolbar_bounds, show_toolbar);
    params.SetTop(toolbar_bounds.bottom());
  }

  // Tabstrip must be hidden if it's not laid out.
  if (delegate().ShouldLayoutTabStrip() &&
      IsParentedTo(views().horizontal_tab_strip_region_view,
                   views().top_container)) {
    layout.HideViewIfNotPresent(views().horizontal_tab_strip_region_view);
  }

  return gfx::Rect(params.visual_client_area.x(), original_top,
                   params.visual_client_area.width(),
                   params.visual_client_area.y() - original_top);
}

// Lays out titlebar elements, adding them to `layout`, and updating `params`.
// It is assumed that this handles the exclusions in `params`.
void BrowserViewAppLayoutImpl::CalculateTitlebarLayout(
    ProposedLayout& layout,
    BrowserLayoutParams& params) const {
  const bool should_draw_toolbar = delegate().ShouldDrawWebAppFrameToolbar();
  gfx::Rect full_titlebar_bounds;
  if (!delegate().GetUnframedModeEnabled()) {
    full_titlebar_bounds =
        should_draw_toolbar
            ? GetBoundsWithExclusion(params, views().web_app_frame_toolbar)
            : GetBoundsBetweenExclusionZones(params);
  }
  const bool tabstrip_enabled =
      delegate().ShouldLayoutTabStrip() &&
      delegate().GetTabStripType() == TabStripType::kHorizontal;
  const bool overlay_controls_enabled =
      delegate().IsWindowControlsOverlayEnabled();
  CHECK(!tabstrip_enabled || !overlay_controls_enabled)
      << "Cannot enable both overlay and tabs at the same time.";
  if (tabstrip_enabled) {
    full_titlebar_bounds.Union(GetBoundsWithExclusion(
        params, views().horizontal_tab_strip_region_view));
  }

  // Lay out the webapp toolbar.
  gfx::Rect toolbar_rect;
  if (should_draw_toolbar) {
    const int width =
        overlay_controls_enabled || tabstrip_enabled
            ? std::min(
                  full_titlebar_bounds.width(),
                  views().web_app_frame_toolbar->GetPreferredSize().width())
            : full_titlebar_bounds.width();

    // Overlay and tabstrip come before toolbar.
    toolbar_rect = gfx::Rect(full_titlebar_bounds.right() - width,
                             full_titlebar_bounds.y(), width,
                             full_titlebar_bounds.height());
  }
  const std::optional<gfx::Size> available_toolbar_size =
      should_draw_toolbar ? std::make_optional(full_titlebar_bounds.size())
                          : std::nullopt;
  const bool available_toolbar_size_changed =
      web_app_frame_toolbar_available_size_ != available_toolbar_size;
  web_app_frame_toolbar_available_size_ = available_toolbar_size;
  web_app_frame_toolbar_needs_relayout_ =
      should_draw_toolbar && available_toolbar_size_changed &&
      views().web_app_frame_toolbar->size() == toolbar_rect.size() &&
      !views().web_app_frame_toolbar->needs_layout();
  layout.AddChild(views().web_app_frame_toolbar, toolbar_rect,
                  should_draw_toolbar);

  // Lay out title.
  if (views().web_app_window_title) {
    const bool should_show_title =
        should_draw_toolbar && !overlay_controls_enabled && !tabstrip_enabled;
    gfx::Rect title_bounds;
    if (should_show_title) {
      gfx::Rect available =
          views().web_app_frame_toolbar->GetCenterContainerForSize(
              toolbar_rect.size());
      available.Offset(toolbar_rect.OffsetFromOrigin());
      const auto title_alignment = delegate().GetWindowTitleAlignment();
      MaybeAdjustTitleRegionForWindowEdge(available, params, title_alignment);
      switch (title_alignment) {
        case views::LayoutAlignment::kStart:
          title_bounds = available;
          break;
        case views::LayoutAlignment::kCenter: {
          const gfx::Size preferred =
              views().web_app_window_title->GetPreferredSize(
                  {available.width(), available.height()});
          title_bounds =
              gfx::Rect(params.visual_client_area.x(), available.y(),
                        params.visual_client_area.width(), available.height());
          title_bounds.ClampToCenteredSize(preferred);
          title_bounds.AdjustToFit(available);
          break;
        }
        default:
          NOTREACHED();
      }
    }
    layout.AddChild(views().web_app_window_title, title_bounds,
                    should_show_title);
  }

  // Lay out tabstrip if present.
  if (delegate().ShouldLayoutTabStrip()) {
    CHECK_EQ(views().horizontal_tab_strip_region_view->parent(),
             views().web_app_frame_toolbar->parent())
        << "Always expect PWA toolbar and tabstrip to share the same "
           "coordinate basis.";
    gfx::Rect tab_strip_bounds;
    if (tabstrip_enabled) {
      tab_strip_bounds =
          gfx::Rect(full_titlebar_bounds.x(), full_titlebar_bounds.y(),
                    full_titlebar_bounds.width() - toolbar_rect.width(),
                    full_titlebar_bounds.height());
    }
    layout.AddChild(views().horizontal_tab_strip_region_view, tab_strip_bounds,
                    tabstrip_enabled);
  }

  // Update the overlay if present.
  if (overlay_controls_enabled && should_draw_toolbar) {
    // Unfortunately, the overlay is not a view in the same sense as the other
    // views and must be updated separately.
    overlay_rect_ =
        gfx::Rect(full_titlebar_bounds.x(), full_titlebar_bounds.y(),
                  full_titlebar_bounds.width() - toolbar_rect.width(),
                  full_titlebar_bounds.height());
  } else {
    // Move the available space downward when not in overlay mode (in overlay
    // mode the contents pane will need to render behind the overlay area).
    // Also, if the tabstrip is visible then it needs to be overlapped by the
    // contents slightly to give the impression that the tabs connect to the
    // contents.
    const int tabstrip_adjustment =
        tabstrip_enabled
            ? GetLayoutConstant(LayoutConstant::kTabstripToolbarOverlap)
            : 0;
    params.SetTop(full_titlebar_bounds.bottom() - tabstrip_adjustment);
    overlay_rect_ = std::nullopt;
  }
}

void BrowserViewAppLayoutImpl::DoPostLayoutVisualAdjustments(
    const BrowserLayoutParams&) {
  // If the titlebar space available to the toolbar changed without resizing the
  // toolbar itself, invalidate it so animating descendants re-query the updated
  // available size. When the toolbar is parented to `TopContainerView`
  // (immersive mode), the invalidation propagates to `BrowserView` and the
  // toolbar is laid out in the next pass instead. That pass only happens when
  // the available size changes, so it can't loop.
  if (std::exchange(web_app_frame_toolbar_needs_relayout_, false) &&
      views().web_app_frame_toolbar) {
    views().web_app_frame_toolbar->InvalidateLayout(
        /*avoid_propagate_during_layout=*/true);
  }

  // Update the window controls overlay.
  if (overlay_rect_ && delegate().IsWindowControlsOverlayEnabled()) {
    delegate().UpdateWindowControlsOverlay(*overlay_rect_);
  }

  // Update the app title text label if necessary.
  // This logic is being moved out of the various browser frame implementations,
  // as layout of the titlebar is no longer delegated to the frame.
  if (views().web_app_window_title &&
      views().web_app_window_title->GetVisible()) {
    auto& label = *views().web_app_window_title;
    // Ensure that alignment is set based on title alignment reported by the
    // delegate; this is required in addition to placing the label in the
    // correct place, and the choice of alignment can vary even on the same
    // platform.
    //
    // A few notes:
    //  - ALIGN_LEFT is automatically mirrored in RtL.
    //  - Currently only leading and center alignments are supported.
    //  - Both fetching alignment and applying it are inexpensive, unless the
    //    alignment actually changes (which it should almost never do).
    label.SetHorizontalAlignment(delegate().GetWindowTitleAlignment() ==
                                         views::LayoutAlignment::kStart
                                     ? gfx::ALIGN_LEFT
                                     : gfx::ALIGN_CENTER);
#if BUILDFLAG(IS_MAC)
    // The background of the title area is always opaquely drawn, but when in
    // immersive fullscreen, it is drawn in a way that isn't detected by the
    // DCHECK in Label. As such, disable the DCHECK.
    label.SetSkipSubpixelRenderingOpacityCheck(
        delegate().GetImmersiveModeController()->IsEnabled());
#elif BUILDFLAG(IS_WIN)
    label.SetSubpixelRenderingEnabled(false);
    label.SetAutoColorReadabilityEnabled(false);
#elif BUILDFLAG(IS_LINUX)
    label.SetSubpixelRenderingEnabled(false);
#endif
  }
}
