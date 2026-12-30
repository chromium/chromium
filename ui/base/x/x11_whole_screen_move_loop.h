// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_X_X11_WHOLE_SCREEN_MOVE_LOOP_H_
#define UI_BASE_X_X11_WHOLE_SCREEN_MOVE_LOOP_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <vector>

#include "base/component_export.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "ui/base/x/x11_move_loop.h"
#include "ui/base/x/x11_move_loop_delegate.h"
#include "ui/events/platform/platform_event_dispatcher.h"
#include "ui/events/pointer_details.h"
#include "ui/gfx/geometry/vector2d_f.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/x/connection.h"

namespace x11 {
class ScopedEventSelector;
}

namespace ui {
class MouseEvent;
class ScopedEventDispatcher;

// Runs a nested run loop and grabs the mouse. This is used to implement
// dragging.
class COMPONENT_EXPORT(UI_BASE_X) X11WholeScreenMoveLoop
    : public X11MoveLoop,
      public ui::PlatformEventDispatcher {
 public:
  explicit X11WholeScreenMoveLoop(X11MoveLoopDelegate* delegate);

  X11WholeScreenMoveLoop(const X11WholeScreenMoveLoop&) = delete;
  X11WholeScreenMoveLoop& operator=(const X11WholeScreenMoveLoop&) = delete;

  ~X11WholeScreenMoveLoop() override;

  // ui:::PlatformEventDispatcher:
  bool CanDispatchEvent(const ui::PlatformEvent& event) override;
  uint32_t DispatchEvent(const ui::PlatformEvent& event) override;

  // X11MoveLoop:
  bool RunMoveLoop(bool can_grab_pointer,
                   scoped_refptr<ui::X11Cursor> old_cursor,
                   scoped_refptr<ui::X11Cursor> new_cursor,
                   base::OnceClosure started_callback) override;
  void UpdateCursor(scoped_refptr<ui::X11Cursor> cursor) override;
  void EndMoveLoop() override;

  // Restricts this loop to mouse drag input. Touch events are ignored, though
  // ended touch sequences are still recorded in `consumed_touches_`.
  void RestrictToMouse();

  // Restricts this loop to touch input from `touch_id`. Mouse events and other
  // touch sequences are ignored, though ended touch sequences are still
  // recorded in `consumed_touches_`.
  void RestrictToTouch(PointerId touch_id);

  // Returns and clears the ids of the touch sequences whose release or cancel
  // was consumed by the last loop, so it never reached the window the touch
  // was targeted at. The caller is expected to end them (e.g. by dispatching a
  // touch cancel) once the loop has returned; otherwise they remain active
  // indefinitely.
  std::vector<PointerId> TakeConsumedTouches();

  // Returns true if the last loop grabbed the pointer itself. Releasing that
  // grab when the loop ends also ends every touch sequence that was still
  // active, and the X server reports their end relative to the loop's own
  // input window, so it never reaches the window the touch was targeted at.
  // The caller is expected to end all touch sequences that are still active
  // once the loop has returned.
  bool grabbed_pointer() const { return grabbed_pointer_; }

 private:
  // Grabs the pointer, setting the mouse cursor to |cursor|. Returns true if
  // successful.
  bool GrabPointer(scoped_refptr<X11Cursor> cursor);

  void GrabEscKey();

  // Creates an input-only window to be used during the drag.
  void CreateDragInputWindow(x11::Connection* connection);

  void PostDispatchIfNeeded(const ui::MouseEvent& event);

  raw_ptr<X11MoveLoopDelegate> delegate_;

  // Are we running a nested run loop from RunMoveLoop()?
  bool in_move_loop_;
  std::unique_ptr<ui::ScopedEventDispatcher> nested_dispatcher_;

  // Cursor in use prior to the move loop starting. Restored when the move loop
  // quits.
  scoped_refptr<X11Cursor> initial_cursor_;

  // An invisible InputOnly window. Keyboard grab and sometimes mouse grab
  // are set on this window.
  x11::Window grab_input_window_;

  // Events selected on |grab_input_window_|.
  x11::ScopedEventSelector grab_input_window_events_;

  // Whether the pointer was grabbed on |grab_input_window_|.
  bool grabbed_pointer_;

  base::OnceClosure quit_closure_;

  // Keeps track of whether the move-loop is cancled by the user (e.g. by
  // pressing escape).
  bool canceled_;

  // Ids of the touch sequences whose release or cancel was consumed by the
  // loop.
  std::vector<PointerId> consumed_touches_;

  enum class InputMode {
    kAny,
    kMouse,
    kTouch,
  };
  InputMode input_mode_ = InputMode::kAny;
  // Configured bound touch id when `input_mode_` is kTouch.
  std::optional<PointerId> bound_touch_id_;
  // Active bound touch id for the current RunMoveLoop(); cleared once that
  // touch ends so a later touch reusing the same slot cannot drive the drag.
  std::optional<PointerId> active_touch_id_;

  base::WeakPtrFactory<X11WholeScreenMoveLoop> weak_factory_{this};
};

}  // namespace ui

#endif  // UI_BASE_X_X11_WHOLE_SCREEN_MOVE_LOOP_H_
