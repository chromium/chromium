// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_INPUT_CURSOR_MANAGER_H_
#define COMPONENTS_INPUT_CURSOR_MANAGER_H_

#include <functional>
#include <map>
#include <optional>
#include <vector>

#include "base/component_export.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "components/input/render_widget_host_view_input_observer.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/gfx/geometry/point_f.h"

namespace blink {
class WebMouseEvent;
}  // namespace blink

namespace input {

class RenderWidgetHostViewInput;

// CursorManager coordinates mouse cursors for multiple RenderWidgetHostViews
// on a single page. It is owned by the top-level RenderWidgetHostView and
// calls back to its DisplayCursor method when the cursor needs to change,
// either because the mouse moved over a different view, because a cursor
// update was received for the current view, or because pointer motion /
// viewport changes alter custom cursor containment.
class COMPONENT_EXPORT(INPUT) CursorManager final
    : public RenderWidgetHostViewInputObserver {
 public:
  explicit CursorManager(RenderWidgetHostViewInput* root);
  ~CursorManager() override;

  // RenderWidgetHostViewInputObserver:
  void OnRenderWidgetHostViewInputDestroyed(
      RenderWidgetHostViewInput* view) override;

  // Called for any RenderWidgetHostView that received a web-originated
  // UpdateCursor message from its renderer process. Custom cursors are only
  // displayed while their rendered bounds are fully contained within
  // `root_view_`'s visible viewport.
  void UpdateCursor(RenderWidgetHostViewInput* view, const ui::Cursor& cursor);

  // Called for browser-supplied cursors (such as DevTools eye-dropper or touch
  // emulation) that are exempt from web custom cursor viewport containment
  // checks.
  void UpdateBrowserCursor(RenderWidgetHostViewInput* view,
                           const ui::Cursor& cursor);

  // Updates or clears the latest pointer position in `root_view_` DIP
  // coordinates and re-evaluates custom cursor viewport containment.
  void UpdateCursorPosition(const gfx::PointF& position_in_root);
  void ClearCursorPosition();
  void UpdateCursorPositionForMouseEvent(const blink::WebMouseEvent& event);

  // Updates the pointer position in `root_view_` DIP coordinates while the
  // pointer is over a surface that overrides `view_under_cursor_` (such as an
  // UnboundedSurfaceWindow). Cleared when `SetViewUnderCursorOverride(nullptr)`
  // is called.
  void UpdateCursorPositionOverride(const gfx::PointF& position_in_root);

  bool HasViewUnderCursorOverride() const {
    return view_under_cursor_override_ != nullptr;
  }

  // Re-evaluates custom cursor containment when `root_view_`'s visible
  // viewport bounds, insets, or cursor accessibility scaling change.
  void RefreshCursor();

  // Called when the mouse moves over a different RenderWidgetHostView.
  void UpdateViewUnderCursor(RenderWidgetHostViewInput*);

  // Overrides the view under the cursor while the pointer is over a surface
  // that dispatches mouse events outside RenderWidgetHostInputEventRouter
  // (such as an UnboundedSurfaceWindow). Passing nullptr clears the override
  // and falls back to the view last set by UpdateViewUnderCursor.
  void SetViewUnderCursorOverride(RenderWidgetHostViewInput*);

  // Notification of a RenderWidgetHostView being destroyed, so that its
  // cursor map entry can be removed if it has one. Clears
  // `view_under_cursor_override_` if it matches, and falls back to
  // `root_view_` if `view_under_cursor_` is destroyed.
  void ViewBeingDestroyed(RenderWidgetHostViewInput*);

  // Called by any RenderWidgetHostView before updating the tooltip text to
  // validate that the tooltip text being updated is for the view under the
  // cursor. This is only used for cursor triggered tooltips.
  bool IsViewUnderCursor(RenderWidgetHostViewInput*) const;

  // Disallows custom cursors whose height or width are larger or equal to
  // `max_dimension` DIPs.
  [[nodiscard]] base::ScopedClosureRunner CreateDisallowCustomCursorScope(
      int max_dimension_dips);

  // Accessor for browser tests, enabling verification of the cursor_map_.
  // Returns false if the provided View is not in the map, and outputs
  // the cursor otherwise.
  bool GetCursorForTesting(RenderWidgetHostViewInput*, ui::Cursor&);

  ui::mojom::CursorType GetLastSetCursorTypeForTesting() const {
    return last_displayed_cursor_type_;
  }

 private:
  enum class CursorSource {
    kWeb,
    kBrowser,
  };

  struct CursorEntry {
    ui::Cursor cursor;
    CursorSource source = CursorSource::kWeb;

    bool RequiresViewportContainment() const;
  };

  void UpdateCursorInternal(RenderWidgetHostViewInput* view,
                            const ui::Cursor& cursor,
                            CursorSource source);
  void UpdatePositionSlot(std::optional<gfx::PointF>& slot,
                          std::optional<gfx::PointF> new_position,
                          bool affects_effective_view);
  const CursorEntry* FindEffectiveCursorEntry() const;
  bool IsCursorAllowed(const CursorEntry& entry) const;
  bool IsCursorContainedInViewport(const ui::Cursor& cursor) const;
  std::optional<gfx::PointF> EffectiveCursorPosition() const;
  void DisallowCustomCursorScopeExpired(int max_dimension_dips);
  RenderWidgetHostViewInput* EffectiveViewUnderCursor() const;
  void UpdateCursor();

  void AddObservation(RenderWidgetHostViewInput* view);
  void RemoveObservation(RenderWidgetHostViewInput* view);

  // Stores the last received cursor from each RenderWidgetHostView.
  std::map<raw_ptr<RenderWidgetHostViewInput>, CursorEntry, std::less<>>
      cursor_map_;

  base::ScopedMultiSourceObservation<RenderWidgetHostViewInput,
                                     RenderWidgetHostViewInputObserver>
      observations_{this};

  // The view currently underneath the cursor, which corresponds to the cursor
  // currently displayed unless overridden by `view_under_cursor_override_`.
  raw_ptr<RenderWidgetHostViewInput> view_under_cursor_;

  // Optional override set while the pointer is over a surface that routes
  // mouse events outside RenderWidgetHostInputEventRouter.
  raw_ptr<RenderWidgetHostViewInput> view_under_cursor_override_ = nullptr;

  // Latest pointer positions in `root_view_` DIP coordinates for regular
  // input and for override surfaces, respectively.
  std::optional<gfx::PointF> cursor_position_;
  std::optional<gfx::PointF> cursor_position_override_;

  // The root view is the target for DisplayCursor calls whenever the active
  // cursor needs to change. Cleared when the root view is destroyed.
  raw_ptr<RenderWidgetHostViewInput> root_view_;

  // Restrictions on the maximum dimension (either width or height) imposed
  // on custom cursors.
  // Restrictions can be created by `CreateDisallowCustomCursorScope`.
  std::vector<int> dimension_restrictions_;

  ui::mojom::CursorType last_displayed_cursor_type_ =
      ui::mojom::CursorType::kNull;

  base::WeakPtrFactory<CursorManager> weak_factory_{this};
};

}  // namespace input

#endif  // COMPONENTS_INPUT_CURSOR_MANAGER_H_
