// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/input/cursor_manager.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "components/input/features.h"
#include "components/input/render_widget_host_view_input.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/size_conversions.h"
#include "ui/gfx/geometry/size_f.h"
#include "ui/gfx/geometry/skia_conversions.h"

namespace input {

bool CursorManager::CursorEntry::RequiresViewportContainment() const {
  return source == CursorSource::kWeb &&
         cursor.type() == ui::mojom::CursorType::kCustom &&
         !cursor.custom_bitmap().empty();
}

CursorManager::CursorManager(RenderWidgetHostViewInput* root)
    : view_under_cursor_(root), root_view_(root) {
  AddObservation(root);
}

CursorManager::~CursorManager() = default;

void CursorManager::UpdateCursor(RenderWidgetHostViewInput* view,
                                 const ui::Cursor& cursor) {
  UpdateCursorInternal(view, cursor, CursorSource::kWeb);
}

void CursorManager::UpdateBrowserCursor(RenderWidgetHostViewInput* view,
                                        const ui::Cursor& cursor) {
  UpdateCursorInternal(view, cursor, CursorSource::kBrowser);
}

void CursorManager::UpdateCursorInternal(RenderWidgetHostViewInput* view,
                                         const ui::Cursor& cursor,
                                         CursorSource source) {
  if (!root_view_) {
    return;
  }
  AddObservation(view);
  cursor_map_[view] = CursorEntry{cursor, source};
  if (view == EffectiveViewUnderCursor()) {
    UpdateCursor();
  }
}

void CursorManager::UpdatePositionSlot(std::optional<gfx::PointF>& slot,
                                       std::optional<gfx::PointF> new_position,
                                       bool affects_effective_view) {
  if (!root_view_ || slot == new_position) {
    return;
  }
  slot = new_position;
  if (affects_effective_view) {
    RefreshCursor();
  }
}

void CursorManager::UpdateCursorPosition(const gfx::PointF& position_in_root) {
  UpdatePositionSlot(cursor_position_, position_in_root,
                     /*affects_effective_view=*/!view_under_cursor_override_);
}

void CursorManager::ClearCursorPosition() {
  UpdatePositionSlot(cursor_position_, std::nullopt,
                     /*affects_effective_view=*/!view_under_cursor_override_);
}

void CursorManager::UpdateCursorPositionForMouseEvent(
    const blink::WebMouseEvent& event) {
  if (event.GetType() == blink::WebInputEvent::Type::kMouseLeave) {
    ClearCursorPosition();
  } else {
    UpdateCursorPosition(event.PositionInWidget());
  }
}

void CursorManager::UpdateCursorPositionOverride(
    const gfx::PointF& position_in_root) {
  UpdatePositionSlot(cursor_position_override_, position_in_root,
                     /*affects_effective_view=*/!!view_under_cursor_override_);
}

void CursorManager::RefreshCursor() {
  if (!root_view_) {
    return;
  }
  const CursorEntry* entry = FindEffectiveCursorEntry();
  if (!entry || !entry->RequiresViewportContainment()) {
    return;
  }
  const ui::mojom::CursorType desired_type =
      IsCursorAllowed(*entry) ? ui::mojom::CursorType::kCustom
                              : ui::mojom::CursorType::kPointer;
  if (last_displayed_cursor_type_ != desired_type) {
    UpdateCursor();
  }
}

void CursorManager::UpdateViewUnderCursor(RenderWidgetHostViewInput* view) {
  if (!root_view_ || view == view_under_cursor_) {
    return;
  }

  RenderWidgetHostViewInput* previous_effective_view =
      EffectiveViewUnderCursor();
  AddObservation(view);
  view_under_cursor_ = view;
  if (EffectiveViewUnderCursor() != previous_effective_view) {
    // Whenever we switch from one view to another, clear the tooltip: as the
    // mouse moves, the view now controlling the cursor will send a new tooltip,
    // though this is only guaranteed if the view's tooltip is non-empty, so
    // clearing here is important. Tooltips sent from the previous view will be
    // ignored.
    root_view_->UpdateTooltip(std::u16string());
    UpdateCursor();
  }
}

void CursorManager::SetViewUnderCursorOverride(
    RenderWidgetHostViewInput* view) {
  if (!root_view_) {
    return;
  }
  if (view == view_under_cursor_override_) {
    if (!view) {
      cursor_position_override_.reset();
    }
    return;
  }

  RenderWidgetHostViewInput* previous_effective_view =
      EffectiveViewUnderCursor();

  AddObservation(view);
  view_under_cursor_override_ = view;
  if (!view) {
    cursor_position_override_.reset();
  }

  if (EffectiveViewUnderCursor() != previous_effective_view) {
    root_view_->UpdateTooltip(std::u16string());
    UpdateCursor();
  } else {
    RefreshCursor();
  }
}

void CursorManager::ViewBeingDestroyed(RenderWidgetHostViewInput* view) {
  if (!root_view_) {
    return;
  }
  cursor_map_.erase(view);
  RemoveObservation(view);

  if (view == root_view_) {
    // `root_view_` is tearing down (possibly deferred by
    // ScopedInputDispatchPin). Clear active view pointers and stop observing
    // child views so their subsequent destruction cannot call UpdateTooltip()
    // or DisplayCursor() on the disconnected `root_view_`.
    root_view_ = nullptr;
    view_under_cursor_ = nullptr;
    view_under_cursor_override_ = nullptr;
    cursor_map_.clear();
    cursor_position_override_.reset();
    cursor_position_.reset();
    observations_.RemoveAllObservations();
    return;
  }

  if (view == view_under_cursor_override_) {
    SetViewUnderCursorOverride(nullptr);
  }

  // If the view right under the mouse is going away, use the root's cursor
  // until UpdateViewUnderCursor is called again.
  if (view == view_under_cursor_) {
    UpdateViewUnderCursor(root_view_);
  }
}

bool CursorManager::IsViewUnderCursor(RenderWidgetHostViewInput* view) const {
  return view && view == EffectiveViewUnderCursor();
}

base::ScopedClosureRunner CursorManager::CreateDisallowCustomCursorScope(
    int max_dimension_dips) {
  const CursorEntry* entry = FindEffectiveCursorEntry();
  const bool cursor_allowed_before = entry && IsCursorAllowed(*entry);
  dimension_restrictions_.push_back(max_dimension_dips);

  // If the new restriction eliminates the cursor under the current view, update
  // it.
  if (cursor_allowed_before && !IsCursorAllowed(*entry)) {
    UpdateCursor();
  }

  return base::ScopedClosureRunner(
      base::BindOnce(&CursorManager::DisallowCustomCursorScopeExpired,
                     weak_factory_.GetWeakPtr(), max_dimension_dips));
}

bool CursorManager::GetCursorForTesting(RenderWidgetHostViewInput* view,
                                        ui::Cursor& cursor) {
  auto it = cursor_map_.find(view);
  if (it == cursor_map_.end()) {
    return false;
  }

  cursor = it->second.cursor;
  return true;
}

const CursorManager::CursorEntry* CursorManager::FindEffectiveCursorEntry()
    const {
  auto it = cursor_map_.find(EffectiveViewUnderCursor());
  return it != cursor_map_.end() ? &it->second : nullptr;
}

bool CursorManager::IsCursorAllowed(const CursorEntry& entry) const {
  const ui::Cursor& cursor = entry.cursor;
  if (cursor.type() != ui::mojom::CursorType::kCustom) {
    return true;
  }

  if (!dimension_restrictions_.empty()) {
    const int max_dimension_dips = std::ranges::min(dimension_restrictions_);
    const gfx::Size size_in_dip = gfx::ScaleToCeiledSize(
        gfx::SkISizeToSize(cursor.custom_bitmap().dimensions()),
        1 / cursor.image_scale_factor());
    if (std::max(size_in_dip.width(), size_in_dip.height()) >=
        max_dimension_dips) {
      return false;
    }
  }

  if (!entry.RequiresViewportContainment()) {
    return true;
  }

  if (!base::FeatureList::IsEnabled(
          features::kCustomCursorViewportContainment)) {
    return true;
  }

  return IsCursorContainedInViewport(cursor);
}

bool CursorManager::IsCursorContainedInViewport(
    const ui::Cursor& cursor) const {
  if (!root_view_) {
    return false;
  }

  const std::optional<gfx::PointF> position = EffectiveCursorPosition();
  const float image_scale = cursor.image_scale_factor();
  const float accessibility_scale =
      root_view_->GetCursorAccessibilityScaleFactor();
  const gfx::Size viewport_size = root_view_->GetVisibleViewportSize();
  if (!position.has_value() || !std::isfinite(position->x()) ||
      !std::isfinite(position->y()) || viewport_size.IsEmpty() ||
      !std::isfinite(image_scale) || image_scale <= 0.0f ||
      !std::isfinite(accessibility_scale) || accessibility_scale <= 0.0f) {
    return false;
  }

  float effective_scale = std::max(1.0f, accessibility_scale);
  if (const std::optional<int> custom_cursor_size_dip =
          root_view_->GetCustomCursorSizeInDip();
      custom_cursor_size_dip.has_value() && *custom_cursor_size_dip > 0) {
    const float bitmap_height_dip =
        cursor.custom_bitmap().height() / image_scale;
    if (std::isfinite(bitmap_height_dip) && bitmap_height_dip > 0.0f) {
      effective_scale *=
          static_cast<float>(*custom_cursor_size_dip) / bitmap_height_dip;
    }
  }

  const gfx::SizeF size_in_dips(
      (cursor.custom_bitmap().width() * effective_scale) / image_scale,
      (cursor.custom_bitmap().height() * effective_scale) / image_scale);
  const gfx::PointF hotspot_in_dips(
      (cursor.custom_hotspot().x() * effective_scale) / image_scale,
      (cursor.custom_hotspot().y() * effective_scale) / image_scale);
  if (!std::isfinite(size_in_dips.width()) ||
      !std::isfinite(size_in_dips.height()) ||
      !std::isfinite(hotspot_in_dips.x()) ||
      !std::isfinite(hotspot_in_dips.y())) {
    return false;
  }

  const gfx::RectF cursor_rect(*position - hotspot_in_dips.OffsetFromOrigin(),
                               size_in_dips);
  if (!std::isfinite(cursor_rect.x()) || !std::isfinite(cursor_rect.y()) ||
      !std::isfinite(cursor_rect.right()) ||
      !std::isfinite(cursor_rect.bottom())) {
    return false;
  }

  const gfx::RectF viewport_rect{gfx::SizeF(viewport_size)};
  return viewport_rect.Contains(cursor_rect);
}

std::optional<gfx::PointF> CursorManager::EffectiveCursorPosition() const {
  return view_under_cursor_override_ ? cursor_position_override_
                                     : cursor_position_;
}

void CursorManager::DisallowCustomCursorScopeExpired(int max_dimension_dips) {
  const CursorEntry* entry = FindEffectiveCursorEntry();
  const bool cursor_allowed_before = entry && IsCursorAllowed(*entry);

  auto it = std::ranges::find(dimension_restrictions_, max_dimension_dips);
  CHECK(it != dimension_restrictions_.end());
  dimension_restrictions_.erase(it);

  if (entry && !cursor_allowed_before && IsCursorAllowed(*entry)) {
    UpdateCursor();
  }
}

RenderWidgetHostViewInput* CursorManager::EffectiveViewUnderCursor() const {
  return view_under_cursor_override_ ? view_under_cursor_override_.get()
                                     : view_under_cursor_.get();
}

void CursorManager::UpdateCursor() {
  if (!root_view_) {
    return;
  }

  ui::Cursor cursor(ui::mojom::CursorType::kPointer);

  if (const CursorEntry* entry = FindEffectiveCursorEntry();
      entry && IsCursorAllowed(*entry)) {
    cursor = entry->cursor;
  }

  last_displayed_cursor_type_ = cursor.type();

  root_view_->DisplayCursor(cursor);
}

void CursorManager::OnRenderWidgetHostViewInputDestroyed(
    RenderWidgetHostViewInput* view) {
  ViewBeingDestroyed(view);
}

void CursorManager::AddObservation(RenderWidgetHostViewInput* view) {
  if (root_view_ && view && !observations_.IsObservingSource(view)) {
    observations_.AddObservation(view);
  }
}

void CursorManager::RemoveObservation(RenderWidgetHostViewInput* view) {
  if (view && observations_.IsObservingSource(view)) {
    observations_.RemoveObservation(view);
  }
}

}  // namespace input
