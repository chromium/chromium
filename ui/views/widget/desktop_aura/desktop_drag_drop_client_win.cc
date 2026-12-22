// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/desktop_aura/desktop_drag_drop_client_win.h"

#include <bit>
#include <memory>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/threading/hang_watcher.h"
#include "ui/aura/client/drag_drop_client_observer.h"
#include "ui/aura/env.h"
#include "ui/aura/env_input_state_controller.h"
#include "ui/aura/window_observer.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drag_source_win.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom-shared.h"
#include "ui/base/dragdrop/os_exchange_data_provider_win.h"
#include "ui/base/win/event_creation_utils.h"
#include "ui/display/win/screen_win.h"
#include "ui/events/pointer_details.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/desktop_aura/desktop_drop_target_win.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_win.h"

namespace views {

namespace {

class SourceWindowObserver : public aura::WindowObserver {
 public:
  explicit SourceWindowObserver(aura::Window* window)
      : scoped_observation_(this) {
    scoped_observation_.Observe(window);
  }

  // aura::WindowObserver:
  void OnWindowDestroying(aura::Window* window) override {
    source_window_alive_ = false;
    scoped_observation_.Reset();
  }

  bool source_window_alive() { return source_window_alive_; }

 private:
  bool source_window_alive_ = true;
  base::ScopedObservation<aura::Window, aura::WindowObserver>
      scoped_observation_;
};

bool g_is_dragging = false;

// Number of live ScopedSuppressForWindowMove() scopes. A counter allows
// independent scopes, such as a pre-threshold click-hold and a move loop, to
// overlap and be destroyed in any order without leaving drags permanently
// suppressed or prematurely enabled.
int g_window_move_suppression_count = 0;

}  // namespace

// static
base::ScopedClosureRunner
DesktopDragDropClientWin::ScopedSuppressForWindowMove() {
  ++g_window_move_suppression_count;
  return base::ScopedClosureRunner(base::BindOnce([] {
    CHECK_GT(g_window_move_suppression_count, 0);
    --g_window_move_suppression_count;
  }));
}

// static
bool DesktopDragDropClientWin::IsDragInProgress() {
  return g_is_dragging;
}

// static
bool DesktopDragDropClientWin::IsDragInProgressOrSuppressedForTesting() {
  return g_is_dragging || g_window_move_suppression_count > 0;
}

// static
base::ScopedClosureRunner
DesktopDragDropClientWin::ScopedDragInProgressForTesting() {
  CHECK_IS_TEST();
  CHECK(!g_is_dragging);
  g_is_dragging = true;
  return base::ScopedClosureRunner(base::BindOnce([] {
    CHECK(g_is_dragging);
    g_is_dragging = false;
  }));
}

DesktopDragDropClientWin::DesktopDragDropClientWin(
    aura::Window* root_window,
    HWND window,
    DesktopWindowTreeHostWin* desktop_host)
    : desktop_host_(desktop_host) {
  drop_target_ = new DesktopDropTargetWin(root_window);
  drop_target_->Init(window);
}

DesktopDragDropClientWin::~DesktopDragDropClientWin() {
  observers_.Notify(
      &aura::client::DragDropClientObserver::OnDragDropClientDestroying);
  if (g_is_dragging) {
    DragCancel();
  }
}

ui::mojom::DragOperation DesktopDragDropClientWin::StartDragAndDrop(
    std::unique_ptr<ui::OSExchangeData> data,
    aura::Window* root_window,
    aura::Window* source_window,
    const gfx::Point& screen_location,
    int allowed_operations,
    ui::mojom::DragEventSource source) {
  CHECK(!g_is_dragging);
  if (desktop_host_->IsInNativeMoveResizeLoop() ||
      g_window_move_suppression_count > 0) {
    return ui::PreferredDragOperation(
        ui::DragDropTypes::DropEffectToDragOperation(DROPEFFECT_NONE));
  }
  gfx::Point touch_screen_point;
  if (source == ui::mojom::DragEventSource::kTouch) {
    display::Screen* screen = display::Screen::Get();
    CHECK(screen);
    aura::Window* window =
        screen->GetWindowAtScreenPoint(screen->GetCursorScreenPoint());
    touch_screen_point = screen_location;
    source_window->GetHost()->ConvertDIPToPixels(&touch_screen_point);
    // TODO(crbug.com/585657789): Track active touch pointers per host on
    // Windows instead of relying on process-global touch_ids_down(), which
    // can collide across HWNDs.
    const uint32_t touch_ids_down =
        aura::Env::GetInstance()->env_controller()->touch_ids_down();
    const bool touch_over_other_window =
        !window || window->GetRootWindow() != root_window;
    // Check that the cursor is over the window being dragged from; if not,
    // ::DoDragDrop will not do the drag. Also require a single active touch so
    // the drag can be bound to it; another touch already down (e.g. on browser
    // UI) could otherwise move the system cursor during ::DoDragDrop.
    if (!std::has_single_bit(touch_ids_down) || touch_over_other_window) {
      return ui::PreferredDragOperation(
          ui::DragDropTypes::DropEffectToDragOperation(DROPEFFECT_NONE));
    }
    desktop_host_->StartTouchDrag(
        touch_screen_point,
        static_cast<ui::PointerId>(std::countr_zero(touch_ids_down)));
  }
  // Observe the source window to avoid accessing it if the window is
  // destroyed while the drag is ongoing.
  SourceWindowObserver source_window_observer(source_window);
  base::WeakPtr<DesktopDragDropClientWin> alive(weak_factory_.GetWeakPtr());

  drag_source_ = ui::DragSourceWin::Create();
  Microsoft::WRL::ComPtr<ui::DragSourceWin> drag_source_copy = drag_source_;
  drag_source_copy->set_data(data.get());
  ui::OSExchangeDataProviderWin::GetDataObjectImpl(*data)->set_in_drag_loop(
      true);

  DWORD effect;
  base::AutoReset<bool> drag_scoper(&g_is_dragging, true);

  // Never consider the current scope as hung. The hang watching deadline (if
  // any) is not valid since the user can take unbounded time to complete the
  // drag. (http://crbug.com/806174)
  base::HangWatcher::InvalidateActiveExpectations();

  observers_.Notify(&aura::client::DragDropClientObserver::OnDragStarted);

  HRESULT result = ::DoDragDrop(
      ui::OSExchangeDataProviderWin::GetIDataObject(*data.get()),
      drag_source_.Get(),
      ui::DragDropTypes::DragOperationToDropEffect(allowed_operations),
      &effect);
  if (source == ui::mojom::DragEventSource::kTouch) {
    if (source_window_observer.source_window_alive()) {
      // Kill the gesture that initiated the drag to avoid issues with lingering
      // touch events.
      // TODO(crbug.com/585657789): On Windows, this synthetic kTouchCancelled
      // clears the touch's bit in touch_ids_down() even if the finger is still
      // physically down (e.g. Esc mid-drag).
      source_window->CleanupGestureState();
    }
    if (alive) {
      desktop_host_->FinishTouchDrag(touch_screen_point);
    }
  }
  drag_source_copy->set_data(nullptr);

  if (result != DRAGDROP_S_DROP) {
    effect = DROPEFFECT_NONE;
  }

  return ui::PreferredDragOperation(
      ui::DragDropTypes::DropEffectToDragOperation(effect));
}

void DesktopDragDropClientWin::DragCancel() {
  if (drag_source_) {
    drag_source_->CancelDrag();
  }
}

bool DesktopDragDropClientWin::IsDragDropInProgress() {
  return g_is_dragging;
}

void DesktopDragDropClientWin::AddObserver(
    aura::client::DragDropClientObserver* observer) {
  observers_.AddObserver(observer);
}

void DesktopDragDropClientWin::RemoveObserver(
    aura::client::DragDropClientObserver* observer) {
  observers_.RemoveObserver(observer);
}

void DesktopDragDropClientWin::OnNativeWidgetDestroying(HWND window) {
  if (drop_target_.get()) {
    RevokeDragDrop(window);
    drop_target_ = nullptr;
  }
}

}  // namespace views
