// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"

#include <cmath>
#include <optional>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "build/build_config.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/dragging/tab_drag_controller.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "ui/base/class_property.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace {

// Number of outstanding AcquireViewLayer() calls on the view.
DEFINE_UI_CLASS_PROPERTY_KEY(int, kViewLayerRefCount, 0)

}  // namespace

gfx::Rect GetTabStripViewTargetBounds(const views::View* view) {
  CHECK(view);

  const views::View* const parent = view->parent();
  if (!parent || !parent->GetProperty(kHasAnimatingLayoutManagerKey)) {
    return view->bounds();
  }

  const auto* const layout_manager =
      static_cast<const TabCollectionAnimatingLayoutManager*>(
          parent->GetLayoutManager());
  CHECK(layout_manager);

  const views::ChildLayout* const view_layout =
      layout_manager->target_layout().GetLayoutFor(view);
  return view_layout ? view_layout->bounds : view->bounds();
}

const TabStripView* GetTabStripView(const views::View* view) {
  for (const views::View* v = view->parent(); v; v = v->parent()) {
    if (const auto* tab_strip = views::AsViewClass<TabStripView>(v)) {
      return tab_strip;
    }
  }
  return nullptr;
}

TabStripView* GetTabStripView(views::View* view) {
  return const_cast<TabStripView*>(
      GetTabStripView(static_cast<const views::View*>(view)));
}

const views::ScrollView* GetScrollView(const views::View* view) {
  for (const views::View* curr = view->parent(); curr; curr = curr->parent()) {
    if (const auto* sv = views::AsViewClass<views::ScrollView>(curr)) {
      return sv;
    }
  }
  return nullptr;
}

views::ScrollView* GetScrollView(views::View* view) {
  return const_cast<views::ScrollView*>(
      GetScrollView(static_cast<const views::View*>(view)));
}

bool CanScrollAlongAxis(const views::View* view,
                        TabStripOrientation orientation,
                        const ui::GestureEvent& event) {
  const views::ScrollView* scroll_view = GetScrollView(view);
  if (!scroll_view) {
    return false;
  }
  const float dx = std::abs(event.details().scroll_x_hint());
  const float dy = std::abs(event.details().scroll_y_hint());
  if (orientation == TabStripOrientation::kVertical) {
    return scroll_view->IsVerticalContentOverflowing() && dy >= dx;
  }
  return scroll_view->IsHorizontalContentOverflowing() && dx >= dy;
}

void AcquireViewLayer(views::View* view) {
  const int count = view->GetProperty(kViewLayerRefCount);
  view->SetProperty(kViewLayerRefCount, count + 1);
  if (count == 0) {
    view->SetPaintToLayer();
    view->layer()->SetFillsBoundsOpaquely(false);
  }
}

void ReleaseViewLayer(views::View* view) {
  const int count = view->GetProperty(kViewLayerRefCount);
  CHECK_GT(count, 0);
  if (count == 1) {
    view->ClearProperty(kViewLayerRefCount);
    view->DestroyLayer();
  } else {
    view->SetProperty(kViewLayerRefCount, count - 1);
  }
}

void SynthesizeMouseMoveWithoutHoverCardUpdate(
    views::Widget* widget,
    TabStripCollectionController* controller) {
  CHECK(widget);
  CHECK(controller);
  if (!widget->IsVisible() || controller->IsDragging()) {
    return;
  }
  controller->OnHoverStateRefreshed();
  std::optional<base::AutoReset<bool>> suppress_hover_card_show;
  if (TabHoverCardController* hover_card_controller =
          controller->GetHoverCardController()) {
    suppress_hover_card_show.emplace(
        hover_card_controller->ScopedSuppressHoverCardShow());
  }
  widget->SynthesizeMouseMoveEvent();
}

bool ShouldIgnoreTabHoverEvent(const views::View& view,
                               TabStripOrientation orientation,
                               const ui::MouseEvent& event) {
  // Windows synthesizes mouse events during touch drags, and system-DnD-based
  // tab dragging can also deliver mouse events. Ignore those for hover updates.
  if ((event.flags() & ui::EF_FROM_TOUCH) ||
      !CHECK_DEREF(view.GetWidget()).IsMouseEventsEnabled() ||
      TabDragController::IsActive()) {
    return true;
  }

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // Move the hit test area for hovering up so that it is not overlapped by tab
  // hover cards when they are shown.
  // TODO(crbug.com/41467565): Once Linux/CrOS widget transparency is solved,
  // remove that case.
  constexpr int kHoverCardOverlap = 6;
  if (orientation == TabStripOrientation::kHorizontal &&
      event.location().y() >= view.height() - kHoverCardOverlap) {
    return true;
  }
#endif

  return false;
}
