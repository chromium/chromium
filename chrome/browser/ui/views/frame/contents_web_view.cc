// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/contents_web_view.h"

#include "base/debug/dump_without_crashing.h"
#include "build/build_config.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/views/animations/common_animation_values.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/ui/views/frame/multi_contents_background_view.h"
#include "chrome/browser/ui/views/frame/safe_invoke/safe_invoke.h"
#include "chrome/browser/ui/views/frame/web_contents_close_handler.h"
#include "chrome/browser/ui/views/status_bubble_views.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/metadata/metadata_utils.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_source.h"
#include "ui/compositor/layer_solid_color.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

#if defined(USE_AURA)
#include "ui/aura/window.h"
#include "ui/wm/core/window_util.h"
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/actor/actor_util.h"  // nogncheck
#endif

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(ContentsWebView,
                                      kContentsWebViewElementId);

ContentsWebView::ContentsWebView(content::BrowserContext* browser_context)
    : views::WebView(browser_context),
      use_default_deadline_when_animating_(
          browser_animations::GetPanelAnimationType() ==
          browser_animations::PanelAnimationType::
              kContinuousFrameResizeWithSurfaceSync) {
  // Draws the ContentsWebView background.
  SetPaintToLayer(ui::LAYER_SOLID_COLOR);
  SetProperty(views::kElementIdentifierKey, kContentsWebViewElementId);
  status_bubble_ = std::make_unique<StatusBubbleViews>(this);
  status_bubble_->Reposition();
  web_contents_close_handler_ = std::make_unique<WebContentsCloseHandler>(this);
}

ContentsWebView::~ContentsWebView() = default;

StatusBubbleViews* ContentsWebView::GetStatusBubble() const {
  if (status_bubble_) {
    return status_bubble_.get();
  }
  return nullptr;
}

WebContentsCloseHandler* ContentsWebView::GetWebContentsCloseHandler() const {
  return web_contents_close_handler_.get();
}

void ContentsWebView::SetBackgroundVisible(bool background_visible) {
  background_visible_ = background_visible;
  if (GetWidget()) {
    UpdateBackgroundColor();
  }
}

const gfx::RoundedCornersF& ContentsWebView::GetBackgroundRadii() const {
  return background_radii_;
}

void ContentsWebView::SetBackgroundRadii(const gfx::RoundedCornersF& radii) {
  ui::Layer* background_layer = layer();

  CHECK(background_layer);
  background_radii_ = radii;
  background_layer->SetRoundedCornerRadius(GetUnderlayRoundedCorners(radii));
  background_layer->SetIsFastRoundedCorner(true);
  if (status_bubble_) {
    status_bubble_->SetContentsCornerRadii(radii);
  }
}

void ContentsWebView::SetIsAnimatingBounds(bool is_animating,
                                           bool is_origin_changing) {
  if (is_animating_bounds_ == is_animating) {
    return;
  }

  is_animating_bounds_ = is_animating;

  if (is_animating_bounds_) {
    if (status_bubble_) {
      status_bubble_->Hide();
    }

    if (use_default_deadline_when_animating_ && is_origin_changing) {
      // Update the render widget host view to set to use default deadline when
      // animating. This is a best effort synchronization between browser and
      // web contents.
      SafeInvoke(web_contents())
          .Then(&content::WebContents::GetRenderWidgetHostView)
          .Then(&content::RenderWidgetHostView::
                    SetShouldUseDefaultDeadlineOnResize,
                /*enable=*/true);
    }
  } else {
    if (status_bubble_) {
      status_bubble_->Reposition();
    }

    if (use_default_deadline_when_animating_) {
      SafeInvoke(web_contents())
          .Then(&content::WebContents::GetRenderWidgetHostView)
          .Then(&content::RenderWidgetHostView::
                    SetShouldUseDefaultDeadlineOnResize,
                /*enable=*/false);
    }
  }
}

void ContentsWebView::UpdateIsBlockedByModal() {
  bool is_blocked = false;
  if (web_contents()) {
    if (auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents())) {
      is_blocked = tab->IsBlocked();
    }
  }
  holder()->SetProperty(views::kIsBlockedByModalKey, is_blocked);
}

bool ContentsWebView::GetNeedsNotificationWhenVisibleBoundsChange() const {
  return true;
}

void ContentsWebView::OnVisibleBoundsChanged() {
  // If we are animating, the status bubble is hidden and avoid reposition the
  // bubble as an optimization since it's expensive on some platform.
  if (!is_animating_bounds_ && status_bubble_) {
    status_bubble_->Reposition();
  }
}

void ContentsWebView::OnThemeChanged() {
  views::WebView::OnThemeChanged();
  UpdateBackgroundColor();
}

void ContentsWebView::OnLetterboxingChanged() {
  if (GetWidget()) {
    UpdateBackgroundColor();
  }
}

void ContentsWebView::SetWebContents(content::WebContents* web_contents) {
  views::WebView::SetWebContents(web_contents);
  if (web_contents == nullptr) {
    status_bubble_.reset();
    holder()->SetProperty(views::kIsBlockedByModalKey, false);
    // Early exit: Without web contents, views dependent on ContentsWebView's
    // bounds cannot be properly created or positioned. These views will
    // initialize later when valid web contents exist.
    return;
  }

  UpdateIsBlockedByModal();

  if (!status_bubble_) {
    status_bubble_ = std::make_unique<StatusBubbleViews>(this);
    status_bubble_->SetContentsCornerRadii(background_radii_);
    status_bubble_->Reposition();
  }

  // Ensure any dialogs already showing for the webcontents gets
  // re-centered when the active tab changes or a split tab is created.
  SafeInvoke(
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents))
      .Then(&web_modal::WebContentsModalDialogManager::UpdateDialogHost);
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
void ContentsWebView::DidGetUserInteraction(const blink::WebInputEvent& event) {
  // If the user interacts with the web contents, ensure it is activated.
  // This handles cases where the native window does not receive a focus
  // event, such as when a permission prompt is open in another split view.
  if (event.GetType() != blink::WebInputEvent::Type::kMouseDown &&
      event.GetType() != blink::WebInputEvent::Type::kTouchStart) {
    return;
  }

  // Clicks simulated by the actor must not steal focus or activate the window.
  // This isn't perfect: there are some edge cases, such as short-lived tasks
  // (less than a few seconds), where user input is not blocked, so real clicks
  // skip this too.
  if (actor::HaveActiveTaskForContents(web_contents())) {
    return;
  }

  // RequestFocus() ensures the container view receives focus,
  // which is sufficient to update the browser UI.
  if (!HasFocus()) {
    RequestFocus();
  }
}
#endif

void ContentsWebView::UpdateBackgroundColor() {
  ui::ColorProviderSource* color_provider_source =
      GetColorProviderSourceForWebContents();
  if (!color_provider_source) {
    return;
  }
  const ui::ColorProvider* color_provider =
      color_provider_source->GetColorProvider();
  if (!color_provider) {
    return;
  }
  const SkColor color = color_provider->GetColor(
      is_letterboxing() ? kColorWebContentsBackgroundLetterboxing
                        : kColorWebContentsBackground);
  // `color` must be opaque, see RenderWidgetHostView::SetBackgroundColor() for
  // details.
  // TODO(crbug.com/456309057): Update this to be a CHECK.
  if (SkColorGetA(color) != SK_AlphaOPAQUE) {
    base::debug::DumpWithoutCrashing();
    if (background_visible_) {
      return;
    }
  }

  auto* background_layer = layer()->AsSolidColor();
  background_layer->SetColor(
      SkColor4f::FromColor(background_visible_ ? color : SK_ColorTRANSPARENT));

  SafeInvoke(web_contents())
      .Then(&content::WebContents::GetRenderWidgetHostView)
      .Then(&content::RenderWidgetHostView::SetBackgroundColor,
            background_visible_ ? color : SK_ColorTRANSPARENT);
}

std::unique_ptr<ui::Layer> ContentsWebView::RecreateLayer() {
  std::unique_ptr<ui::Layer> old_layer = View::RecreateLayer();

  if (cloned_layer_tree_ && old_layer) {
    // Our layer has been recreated and we have a clone of the WebContents
    // layer. Combined this means we're about to be destroyed and an animation
    // is in effect. The animation cloned our layer, but it won't create another
    // clone of the WebContents layer (|cloned_layer_tree_|). Another clone
    // is not created as the clone has no owner (see CloneChildren()). Because
    // we want the WebContents layer clone to be animated we move it to the
    // old_layer, which is the layer the animation happens on. This animation
    // ends up owning the layer (and all its descendants).
    old_layer->Add(cloned_layer_tree_->release());
    cloned_layer_tree_.reset();
  }

  return old_layer;
}

void ContentsWebView::CloneWebContentsLayer() {
  if (!web_contents()) {
    return;
  }

  views::Widget* widget = GetWidget();
  if (!widget || !widget->GetNativeWindow()) {
    return;
  }

#if defined(USE_AURA)
  // We don't need to clone the layers on non-Aura (Mac), because closing an
  // NSWindow does not animate.
  cloned_layer_tree_ = wm::RecreateLayers(web_contents()->GetNativeView());
#endif
  if (!cloned_layer_tree_ || !cloned_layer_tree_->root()) {
    cloned_layer_tree_.reset();
    return;
  }

  // The cloned layer is in a different coordinate system than our layer (which
  // is now the new parent of the cloned layer). Convert coordinates so that the
  // cloned layer appears at the right location.
  gfx::PointF origin;
  ui::Layer::ConvertPointToLayer(cloned_layer_tree_->root(), layer(),
                                 /*use_target_transform=*/true, &origin);
  cloned_layer_tree_->root()->SetBounds(
      gfx::Rect(gfx::ToFlooredPoint(origin),
                cloned_layer_tree_->root()->bounds().size()));
  layer()->Add(cloned_layer_tree_->root());
}

void ContentsWebView::DestroyClonedLayer() {
  cloned_layer_tree_.reset();
}

ui::ColorProviderSource*
ContentsWebView::GetColorProviderSourceForWebContents() {
  views::Widget* widget = GetWidget();
  if (!widget || widget->IsClosed()) {
    return nullptr;
  }
  if (auto* browser_widget =
          ui::metadata::AsClass<BrowserWidget, views::Widget>(widget)) {
    return &browser_widget->GetWebContentsColorProviderSource();
  }
  return widget;
}

void ContentsWebView::RenderViewReady() {
  // Set the background color to be the theme's ntp background on startup.
  if (GetWidget()) {
    UpdateBackgroundColor();
  }
  WebView::RenderViewReady();
}

BEGIN_METADATA(ContentsWebView)
END_METADATA
