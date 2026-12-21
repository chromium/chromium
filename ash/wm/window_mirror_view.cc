// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/wm/window_mirror_view.h"

#include <algorithm>

#include "ash/wm/desks/desks_util.h"
#include "ash/wm/window_state.h"
#include "ash/wm/window_util.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/env.h"
#include "ui/aura/window.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/decoration/decoration.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/views/widget/widget.h"
#include "ui/wm/core/decoration_controller.h"
#include "ui/wm/core/window_util.h"

namespace ash {
namespace {

void CollectWindowLayers(const aura::Window* window,
                         base::flat_set<const ui::Layer*>& window_layers) {
  window_layers.insert(window->layer());
  for (const aura::Window* child : window->children()) {
    CollectWindowLayers(child, window_layers);
  }
}

}  // namespace

WindowMirrorView::WindowMirrorView(aura::Window* source,
                                   bool show_non_client_view,
                                   bool sync_bounds,
                                   bool exclude_shadow)
    : source_(source),
      show_non_client_view_(show_non_client_view),
      sync_bounds_(sync_bounds),
      exclude_shadow_(exclude_shadow) {
  CHECK(source_);
  source_->AddObserver(this);
}

WindowMirrorView::~WindowMirrorView() {
  // Make sure |source_| has outlived |this|. See crbug.com/681207
  if (source_) {
    DCHECK(source_->layer());
    source_->RemoveObserver(this);
  }
  if (target_) {
    target_->RemoveObserver(this);
  }
}

void WindowMirrorView::RecreateMirrorLayers() {
  if (layer_owner_)
    layer_owner_.reset();

  InitLayerOwner();
}

std::unique_ptr<ui::Layer> WindowMirrorView::RecreateLayer() {
  // Move the mirror layer to the recreated layer for close animation,
  // so that deleting the source_ will not delete the mirror layer.
  std::unique_ptr<ui::Layer> old_layer = views::View::RecreateLayer();
  if (layer_owner_) {
    ui::Layer* old_mirror_layer = layer_owner_->release();
    CHECK(old_mirror_layer);
    old_layer->Add(old_mirror_layer);
  }
  if (source_) {
    InitLayerOwner();
  }
  return old_layer;
}

void WindowMirrorView::OnWindowDestroying(aura::Window* window) {
  if (source_ == window) {
    source_->RemoveObserver(this);
    source_ = nullptr;
  }
  if (target_ == window) {
    target_->RemoveObserver(this);
    target_ = nullptr;
  }
}

gfx::Size WindowMirrorView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  return show_non_client_view_ ? source_->bounds().size()
                               : GetClientAreaBounds().size();
}

void WindowMirrorView::Layout(PassKey) {
  // If |layer_owner_| hasn't been initialized (|this| isn't on screen), no-op.
  if (!layer_owner_ || !source_)
    return;

  // Position at 0, 0.
  GetMirrorLayer()->SetBounds(gfx::Rect(GetMirrorLayer()->bounds().size()));

  if (show_non_client_view_) {
    GetMirrorLayer()->SetTransform(gfx::Transform());
    return;
  }

  gfx::Transform transform;
  gfx::Rect client_area_bounds = GetClientAreaBounds();
  // Scale if necessary.
  if (size() != source_->bounds().size()) {
    const float scale_x =
        width() / static_cast<float>(client_area_bounds.width());
    const float scale_y =
        height() / static_cast<float>(client_area_bounds.height());
    transform.Scale(scale_x, scale_y);
  }
  // Reposition such that the client area is the only part visible.
  transform.Translate(-client_area_bounds.x(), -client_area_bounds.y());
  GetMirrorLayer()->SetTransform(transform);
  GetMirrorLayer()->SetClipRect(client_area_bounds);
}

bool WindowMirrorView::GetNeedsNotificationWhenVisibleBoundsChange() const {
  return true;
}

void WindowMirrorView::OnVisibleBoundsChanged() {
  if (!layer_owner_ && !GetVisibleBounds().IsEmpty())
    InitLayerOwner();
}

void WindowMirrorView::AddedToWidget() {
  // Set and insert the new target window associated with this mirror view.
  target_ = GetWidget()->GetNativeWindow();
  target_->TrackOcclusionState();
  target_->AddObserver(this);

  if (source_) {
    // Force the occlusion tracker to treat the source as visible.
    force_occlusion_tracker_visible_ =
        std::make_unique<aura::WindowOcclusionTracker::ScopedForceVisible>(
            source_);
  } else {
    force_occlusion_tracker_visible_.reset();
  }
}

void WindowMirrorView::RemovedFromWidget() {
  if (target_) {
    target_->RemoveObserver(this);
    target_ = nullptr;
  }
}

ui::Layer* WindowMirrorView::GetMirrorLayerForTesting() {
  if (!layer_owner_) {
    InitLayerOwner();
  }
  return GetMirrorLayer();
}

void WindowMirrorView::InitLayerOwner() {
  base::flat_set<const ui::Layer*> layers_to_exclude;
  if (exclude_shadow_) {
    if (ui::Decoration* decoration =
            ::wm::DecorationController::GetDecorationForWindow(source_)) {
      layers_to_exclude.insert(decoration->layer());
    }
  }

  // Force window layers to be visible when the source window is minimized,
  // tucked offscreen, or on an inactive desk.
  base::flat_set<const ui::Layer*> layers_to_force_visible;
  if (window_util::IsMinimizedOrTucked(source_) ||
      !desks_util::BelongsToActiveDesk(source_)) {
    CollectWindowLayers(source_, layers_to_force_visible);
  }

  layer_owner_ = wm::MirrorLayersWithClosure(
      source_, [&](ui::Layer* src_layer) -> std::unique_ptr<ui::Layer> {
        if (layers_to_exclude.contains(src_layer)) {
          return nullptr;
        }
        const bool is_root = src_layer == source_->layer();
        auto mirror =
            src_layer->Mirror({.sync_bounds = !is_root && sync_bounds_});
        if (is_root) {
          mirror->SetOpacity(1.0f);
        }
        if (layers_to_force_visible.contains(src_layer)) {
          mirror->SetVisible(true);
          mirror->SetOpacity(1.0f);
        }
        return mirror;
      });

  SetPaintToLayer();
  layer()->Add(GetMirrorLayer());

  DeprecatedLayoutImmediately();
}

ui::Layer* WindowMirrorView::GetMirrorLayer() {
  return layer_owner_ ? layer_owner_->root() : nullptr;
}

gfx::Rect WindowMirrorView::GetClientAreaBounds() const {
  DCHECK(!show_non_client_view_);

  const int inset = source_->GetProperty(aura::client::kTopViewInset);
  if (inset > 0) {
    gfx::Rect bounds(source_->bounds().size());
    bounds.Inset(gfx::Insets::TLBR(inset, 0, 0, 0));
    return bounds;
  }
  // The source window may not have a widget in unit tests.
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(source_);
  if (!widget || !widget->client_view())
    return gfx::Rect();
  views::View* client_view = widget->client_view();
  return client_view->ConvertRectToWidget(client_view->GetLocalBounds());
}

BEGIN_METADATA(WindowMirrorView)
END_METADATA

}  // namespace ash
