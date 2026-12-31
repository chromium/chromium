// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/rounded_omnibox_results_frame.h"

#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_aim_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "components/omnibox/common/omnibox_features.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view_utils.h"

#if defined(USE_AURA)
#include "ui/aura/window.h"
#include "ui/aura/window_targeter.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "ui/views/widget/native_widget_aura.h"
#endif

namespace {

#if !defined(USE_AURA)

struct WidgetEventPair {
  raw_ptr<views::Widget> widget;
  std::unique_ptr<ui::MouseEvent> event;
};

#if BUILDFLAG(IS_MAC)
views::Widget* GetImmersiveFullscreenWidgetForEvent(
    views::View* this_view,
    const ui::MouseEvent* this_event) {
  const views::Widget* parent_widget = this_view->GetWidget()->parent();
  BrowserView* browser_view = BrowserView::GetBrowserViewForNativeWindow(
      parent_widget->GetNativeWindow());

  // If the results window is not a child of the overlay widget we are not in
  // immersive fullscreen.
  if (browser_view->overlay_widget() != parent_widget) {
    return nullptr;
  }

  gfx::Point screen_location = this_event->location();
  views::View::ConvertPointToScreen(this_view, &screen_location);

  // If the event is located in the location bar send the event to the overlay
  // widget to handle text selection.
  if (browser_view->GetLocationBar()->BoundsInScreen().Contains(
          screen_location)) {
    return browser_view->overlay_widget();
  }

  {
    // If the event is located in the content view send the event to the browser
    // widget.
    gfx::Point event_location = screen_location;
    views::View::ConvertPointFromScreen(browser_view->contents_container(),
                                        &event_location);
    if (browser_view->contents_container()->HitTestPoint(event_location)) {
      return browser_view->GetWidget();
    }
  }

  // In immersive fullscreen with tabs enabled the floating results shadow
  // spreads into the tab strip area which is hosted in yet another separate
  // widget, the tab widget. Send the rest of the events to the tab widget. This
  // will allow for tab strip interaction in the area covered by the shadow and
  // accurate tab hover card dismissal.
  if (browser_view->tab_overlay_widget() &&
      browser_view->tab_overlay_widget()->IsVisible()) {
    return browser_view->tab_overlay_widget();
  }

  // When vertical tabs are active, the vertical tab strip stays in the browser
  // widget below the toolbar overlay rather than in an overlay widget. Route
  // shadow events over the unobstructed vertical tab strip (below the overlay
  // widget, including in autohide mode where the overlay hovers over the
  // browser widget) to the browser widget.
  if (browser_view->ShouldDrawVerticalTabStrip() &&
      screen_location.y() >=
          browser_view->overlay_widget()->GetWindowBoundsInScreen().bottom()) {
    if (views::View* tab_strip = browser_view->tab_strip_view();
        tab_strip && tab_strip->IsDrawn() &&
        tab_strip->GetWidget() == browser_view->GetWidget()) {
      gfx::Point event_location = screen_location;
      views::View::ConvertPointFromScreen(tab_strip, &event_location);
      if (tab_strip->HitTestPoint(event_location)) {
        return browser_view->GetWidget();
      }
    }
  }

  // If the tab overlay widget is not shown (e.g. horizontal tabs are not in a
  // separate overlay, or the event is over the toolbar overlay with vertical
  // tabs active), send remaining events to the overlay widget for interaction
  // in the area covered by the shadow.
  return browser_view->overlay_widget();
}
#endif

WidgetEventPair GetParentWidgetAndEvent(views::View* this_view,
                                        const ui::MouseEvent* this_event) {
  // Note that the floating results view is a top-level widget, so hop up a
  // level before looking for the parent's top-level widget for event
  // forwarding.
  views::Widget* this_widget = this_view->GetWidget();
  views::Widget* parent_widget = this_widget->parent();
  std::unique_ptr<ui::MouseEvent> event(
      static_cast<ui::MouseEvent*>(this_event->Clone().release()));
  if (!parent_widget) {
    return {nullptr, std::move(event)};
  }

// On macOS if the parent widget is the overlay widget we are in immersive
// fullscreen. Don't walk any higher up the tree. The overlay or tab widget will
// handle the event.
// TODO(http://crbug.com/40066999): Remove custom event handling.
#if BUILDFLAG(IS_MAC)
  views::Widget* top_level =
      GetImmersiveFullscreenWidgetForEvent(this_view, this_event)
          ?: parent_widget->GetTopLevelWidgetForNativeView(
                 parent_widget->GetNativeView());
#else
  views::Widget* top_level = parent_widget->GetTopLevelWidgetForNativeView(
      parent_widget->GetNativeView());
#endif

  CHECK_NE(this_widget, top_level, base::NotFatalUntil::M162);
  if (!top_level) {
    return {nullptr, std::move(event)};
  }

  gfx::Point event_location = this_event->location();
  views::View::ConvertPointToScreen(this_view, &event_location);
  views::View::ConvertPointFromScreen(top_level->GetRootView(),
                                      &event_location);

  // Convert location to top level widget coordinate.
  event->set_location(event_location);

#if BUILDFLAG(IS_MAC)
  // Update root_location to match the converted location, so that downstream
  // code comparing root_location across events sees consistent coordinates.
  event->set_root_location(event_location);
#endif

  return {top_level, std::move(event)};
}

#endif  // !USE_AURA

// View at the top of the frame which paints transparent pixels to make a hole
// so that the location bar shows through.
class TopBackgroundView : public views::View {
  METADATA_HEADER(TopBackgroundView, views::View)

 public:
  explicit TopBackgroundView(const LocationBar* location_bar)
      : location_bar_(location_bar) {}

  void OnThemeChanged() override {
    views::View::OnThemeChanged();
    const SkColor background_color =
        GetColorProvider()->GetColor(kColorOmniboxResultsBackground);

    // Paint a stroke of the background color as a 1 px border to hide the
    // underlying antialiased location bar/toolbar edge.  The round rect here is
    // not antialiased, since the goal is to completely cover the underlying
    // pixels, and AA would let those on the edge partly bleed through.
    SetBackground(LocationBarView::CreateRoundRectBackground(
        SK_ColorTRANSPARENT, background_color, location_bar_->Bounds().size(),
        SkBlendMode::kSrc, false));
  }

#if !defined(USE_AURA)
  // For non-Aura platforms, forward mouse events and cursor requests intended
  // for the omnibox to the proper Widgets/Views. For Aura platforms, this is
  // done with an event targeter set up in
  // RoundedOmniboxResultsFrame::AddedToWidget(), below.
 private:
  // Note that mouse moved events can be dispatched through OnMouseEvent, but
  // RootView directly calls OnMouseMoved as well, so override OnMouseMoved as
  // well to catch 'em all.
  void OnMouseMoved(const ui::MouseEvent& event) override {
    auto pair = GetParentWidgetAndEvent(this, &event);
    if (pair.widget) {
      pair.widget->OnMouseEvent(pair.event.get());
    }
  }

  void OnMouseEvent(ui::MouseEvent* event) override {
    auto pair = GetParentWidgetAndEvent(this, event);
    if (pair.widget) {
      pair.widget->OnMouseEvent(pair.event.get());
    }

    // If the original event isn't marked as "handled" then it will propagate up
    // the view hierarchy and might be double-handled.
    // https://crbug.com/41405642
    event->SetHandled();
  }

  ui::Cursor GetCursor(const ui::MouseEvent& event) override {
    const auto pair = GetParentWidgetAndEvent(this, &event);
    if (pair.widget) {
      views::View* omnibox_view =
          pair.widget->GetRootView()->GetEventHandlerForPoint(
              pair.event->location());
      return omnibox_view->GetCursor(*pair.event);
    }

    return ui::Cursor();
  }
#endif  // !USE_AURA

 private:
  raw_ptr<const LocationBar> location_bar_;
};

BEGIN_METADATA(TopBackgroundView)
END_METADATA

BEGIN_VIEW_BUILDER(/* no export*/, TopBackgroundView, views::View)
END_VIEW_BUILDER

}  // namespace

DEFINE_VIEW_BUILDER(/* no export */, TopBackgroundView)

RoundedOmniboxResultsFrame::RoundedOmniboxResultsFrame(
    views::View* contents,
    LocationBar* location_bar,
    bool forward_mouse_events)
    : contents_(contents), forward_mouse_events_(forward_mouse_events) {
  const int corner_radius = views::LayoutProvider::Get()->GetCornerRadiusMetric(
      ChromeShapeContextTokens::kOmniboxExpandedRadius);
  auto* webui_content = GetOmniboxPopupWebUIBaseContent();
  // When the page paints the popup's shadow, this frame must not paint a
  // background, rounded corners or a shadow: the renderer draws all of them,
  // including transparent shadow pixels in the margin around the content.
  draw_shadow_in_webui_ =
      webui_content && webui_content->ShouldDrawShadowInWebUI();
  const bool masks_to_bounds =
      webui_content && webui_content->ShouldSizeWebViewToPreferredHeight();
  // Skipped entirely when the WebUI paints the background itself.
  std::unique_ptr<views::Background> background;
  if (!draw_shadow_in_webui_) {
    background = views::CreateSolidBackground(kColorOmniboxResultsBackground);
  }
  // Host the contents in its own View to simplify layout and customization.
  auto contents_host_builder =
      views::Builder<views::View>()
          .CopyAddressTo(&contents_host_)
          .SetBackground(std::move(background))
          .SetPaintToLayer()
          .CustomConfigure(base::BindOnce(
              [](const int corner_radius, const bool masks_to_bounds,
                 const bool draw_shadow_in_webui, views::View* view) {
                view->layer()->SetFillsBoundsOpaquely(false);
                if (draw_shadow_in_webui) {
                  // Rounded corners would clip the WebUI-drawn shadow.
                  return;
                }
                if (masks_to_bounds) {
                  view->layer()->SetMasksToBounds(true);
                }
                // Use rounded corners.
                view->layer()->SetRoundedCornerRadius(
                    gfx::RoundedCornersF(corner_radius));
                view->layer()->SetIsFastRoundedCorner(true);
              },
              corner_radius, masks_to_bounds, draw_shadow_in_webui_))
          .AddChild(views::Builder<TopBackgroundView>(
                        std::make_unique<TopBackgroundView>(location_bar))
                        .CopyAddressTo(&top_background_));

  auto contents_host = std::move(contents_host_builder).Build();
  contents_host->AddChildViewRaw(contents_.get());

  if (!draw_shadow_in_webui_) {
    SetElevation(kDefaultElevation);
  }

  AddChildView(std::move(contents_host));
}

RoundedOmniboxResultsFrame::~RoundedOmniboxResultsFrame() = default;

// static
void RoundedOmniboxResultsFrame::OnBeforeWidgetInit(
    views::Widget::InitParams* params,
    views::Widget* widget) {
#if BUILDFLAG(IS_WIN)
  if (!base::FeatureList::IsEnabled(features::kOmniboxPopupDesktopWidget)) {
    // On Windows, use an Aura window instead of a native window, because the
    // native window does not support clicking through translucent shadows to
    // the underlying content. Linux and ChromeOS do not need this because they
    // already use Aura for the suggestions dropdown.
    params->native_widget = new views::NativeWidgetAura(widget);
  }
#endif
  params->name = "RoundedOmniboxResultsFrameWindow";

  // Since we are drawing the shadow in Views via the BubbleBorder, we never
  // want our widget to have its own window-manager drawn shadow.
  params->shadow_type = views::Widget::InitParams::ShadowType::kNone;
}

// static
int RoundedOmniboxResultsFrame::GetNonResultSectionHeight(bool include_cutout) {
  return include_cutout
             ? GetLayoutConstant(LayoutConstant::kLocationBarHeight) +
                   GetLocationBarAlignmentInsets().height()
             : 0;
}

// static
gfx::Insets RoundedOmniboxResultsFrame::GetLocationBarAlignmentInsets() {
  if (ui::TouchUiController::Get()->touch_ui()) {
    return gfx::Insets::TLBR(6, 1, 5, 1);
  }
  return gfx::Insets::VH(5, 6);
}

// static
// Popups that paint their own shadow reserve this margin as `body` padding.
// LINT.IfChange(ShadowInsets)
gfx::Insets RoundedOmniboxResultsFrame::GetShadowInsets() {
  return views::BubbleBorder::GetBorderAndShadowInsets(kDefaultElevation);
}
// LINT.ThenChange(//chrome/browser/resources/omnibox_popup/omnibox_popup_document_style.css:ShadowMargin)

std::unique_ptr<views::View> RoundedOmniboxResultsFrame::ExtractContents() {
  auto contents = std::exchange(contents_, nullptr);
  return contents_host_->RemoveChildViewT<views::View>(contents);
}

views::View* RoundedOmniboxResultsFrame::GetContents() {
  return contents_;
}

OmniboxPopupWebUIBaseContent*
RoundedOmniboxResultsFrame::GetOmniboxPopupWebUIBaseContent() {
  views::View* container = GetContents();
  // `container` holds the `OmniboxPopupWebUIBaseContent` as a child. It can be
  // empty before the WebUI content wrapper has finished loading, or after the
  // widget/popup is closed and contents are extracted.
  return container && !container->children().empty()
             ? views::AsViewClass<OmniboxPopupWebUIBaseContent>(
                   container->children().front())
             : nullptr;
}

void RoundedOmniboxResultsFrame::SetCutoutVisibility(bool visible) {
  if (visible == top_background_->GetVisible()) {
    return;
  }
  top_background_->SetVisible(visible);
#if defined(USE_AURA)
  UpdateWindowTargeter();
#endif  // USE_AURA
}

void RoundedOmniboxResultsFrame::SetElevation(int elevation) {
  const int corner_radius = views::LayoutProvider::Get()->GetCornerRadiusMetric(
      ChromeShapeContextTokens::kOmniboxExpandedRadius);
  auto border = std::make_unique<views::BubbleBorder>(
      views::BubbleBorder::Arrow::NONE,
      elevation == 0 ? views::BubbleBorder::Shadow::NO_SHADOW
                     : views::BubbleBorder::Shadow::STANDARD_SHADOW);
  border->set_rounded_corners(gfx::RoundedCornersF(corner_radius));
  if (elevation > 0) {
    border->set_md_shadow_elevation(elevation);
  }
  SetBorder(std::move(border));
#if defined(USE_AURA)
  UpdateWindowTargeter();
#endif  // USE_AURA
}

void RoundedOmniboxResultsFrame::Layout(PassKey) {
  // This is called when the Widget resizes due to results changing. Resizing
  // the Widget is fast on ChromeOS, but slow on other platforms, and can't be
  // animated smoothly.
  // TODO(tapted): Investigate using a static Widget size.
  gfx::Rect bounds = GetContentsBounds();
  contents_host_->SetBoundsRect(bounds);

  if (top_background_->GetVisible()) {
    gfx::Rect top_bounds(contents_host_->GetContentsBounds());
    top_bounds.set_height(GetNonResultSectionHeight(true));
    top_bounds.Inset(GetLocationBarAlignmentInsets());
    top_background_->SetBoundsRect(top_bounds);
  }

  // `contents_` is null once it has been extracted during widget teardown (see
  // `OmniboxPopupPresenterBase::OnWidgetClosed()`). The widget can still be
  // laid out by the compositor between that point and its actual destruction,
  // so there may be nothing left to position.
  if (!contents_) {
    return;
  }

  gfx::Rect results_bounds(contents_host_->GetContentsBounds());
  if (draw_shadow_in_webui_) {
    // The WebUI paints the shadow, so the WebView must cover the whole widget,
    // shadow margin included. There is also no location bar cutout to skip.
    contents_->SetBoundsRect(results_bounds);
    return;
  }
  results_bounds.Inset(GetContentInsets());

  // Align webview horizontal bounds and positioning with the outer view.
  results_bounds.set_x(0);
  results_bounds.set_width(contents_host_->GetContentsBounds().width());

  auto* webui_content = GetOmniboxPopupWebUIBaseContent();
  if (webui_content && webui_content->ShouldSizeWebViewToPreferredHeight()) {
    const int preferred_height = webui_content->GetPreferredSize().height();
    if (preferred_height > 0) {
      results_bounds.set_height(preferred_height);
    }
  } else {
    // Workaround for 1px visual artifact. The WebUI requests a 1px minimum
    // height when empty, creating a visual artifact. Clamping to 0 hides the
    // widget and breaks future resize events. Instead, clamp to a 1x1 centered
    // rect to keep the widget active while making the artifact unnoticeable.
    // TODO(crbug.com/460908495) WebUI should not be sending min height resize
    // requests.
    const bool should_apply_workarounds =
        !webui_content || webui_content->ShouldApplyHeightWorkarounds();
    if (should_apply_workarounds && results_bounds.height() <= 1) {
      results_bounds.ClampToCenteredSize(gfx::Size(1, 1));
    }
  }

  contents_->SetBoundsRect(results_bounds);
}

void RoundedOmniboxResultsFrame::AddedToWidget() {
#if defined(USE_AURA)
  UpdateWindowTargeter();
#endif  // USE_AURA
}

#if defined(USE_AURA)
void RoundedOmniboxResultsFrame::UpdateWindowTargeter() {
  if (!GetWidget() || GetWidget()->GetClientContentsView() != this ||
      !GetWidget()->GetNativeWindow()) {
    return;
  }
  const gfx::Insets insets = GetWindowTargeterInsets();
  auto* window = GetWidget()->GetNativeWindow();
  if (window->targeter()) {
    window->targeter()->SetInsets(insets);
  } else {
    auto results_targeter = std::make_unique<aura::WindowTargeter>();
    results_targeter->SetInsets(insets);
    window->SetEventTargeter(std::move(results_targeter));
  }
}

gfx::Insets RoundedOmniboxResultsFrame::GetWindowTargeterInsets() const {
  // Mouse and touch events in the shadow margin of the Widget pass through to
  // the browser window beneath it.
  gfx::Insets insets = draw_shadow_in_webui_ ? GetShadowInsets() : GetInsets();
  if (forward_mouse_events_) {
    // Also pass through events over the location bar cutout.
    // `GetContentInsets()` is the cutout's height, or 0 when the cutout is
    // hidden.
    insets += GetContentInsets();
  }
  return insets;
}
#endif  // USE_AURA

// Note: The OnMouseMoved function is only called for the shadow area, as mouse-
// moved events are not dispatched through the view hierarchy but are direct-
// dispatched by RootView. This OnMouseEvent function is on the dispatch path
// for all mouse events of the window, so be careful to correctly mark events as
// "handled" above in subviews.
#if !defined(USE_AURA)

// Note that mouse moved events can be dispatched through OnMouseEvent, but
// RootView directly calls OnMouseMoved as well, so override OnMouseMoved as
// well to catch 'em all.
void RoundedOmniboxResultsFrame::OnMouseMoved(const ui::MouseEvent& event) {
  auto pair = GetParentWidgetAndEvent(this, &event);
  if (pair.widget) {
    pair.widget->OnMouseEvent(pair.event.get());
  }
}

void RoundedOmniboxResultsFrame::OnMouseEvent(ui::MouseEvent* event) {
  auto pair = GetParentWidgetAndEvent(this, event);
  if (pair.widget) {
    pair.widget->OnMouseEvent(pair.event.get());
  }
}

#endif  // !USE_AURA

// Insets used to position |contents_| within |contents_host_|.
gfx::Insets RoundedOmniboxResultsFrame::GetContentInsets() const {
  return gfx::Insets::TLBR(
      GetNonResultSectionHeight(top_background_->GetVisible()), 0, 0, 0);
}

BEGIN_METADATA(RoundedOmniboxResultsFrame)
END_METADATA
