// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/desktop_aura/desktop_drag_drop_client_ozone.h"

#include <bit>
#include <memory>
#include <optional>
#include <utility>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "ui/aura/client/capture_client.h"
#include "ui/aura/client/cursor_client.h"
#include "ui/aura/client/drag_drop_client_observer.h"
#include "ui/aura/client/screen_position_client.h"
#include "ui/aura/env.h"
#include "ui/aura/env_input_state_controller.h"
#include "ui/aura/window.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_tracker.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/base/data_transfer_policy/data_transfer_policy_controller.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/events/pointer_details.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/widget/widget.h"
#include "ui/wm/core/window_modality_controller.h"

namespace views {
namespace {

using ::ui::mojom::DragOperation;

// Process-global re-entrancy guard. DesktopDragDropClientOzone is per
// top-level window, so the per-instance drag_context_ check below does not
// catch a second window starting a drag while the first window's nested
// RunMoveLoop is pumping tasks. On X11 that lets a compromised renderer steal
// the global XdndSelection mid-drag. Mirrors desktop_drag_drop_client_win.cc.
bool g_is_dragging = false;

// Number of live ScopedSuppressForWindowMove() scopes. A counter (rather than
// reusing `g_is_dragging` with base::AutoReset) allows independent scopes, such
// as a caption click-hold and a move loop, to overlap and be destroyed in any
// order without leaving drags permanently suppressed or prematurely enabled.
int g_window_move_suppression_count = 0;

// The minimum alpha required so we would treat the pixel as visible.
constexpr uint32_t kMinAlpha = 32;

// Returns true if |image| has any visible regions (defined as having a pixel
// with alpha > |kMinAlpha|).
bool IsValidDragImage(const gfx::ImageSkia& image) {
  if (image.isNull()) {
    return false;
  }

  // Because we need a GL context per window, we do a quick check so that we
  // don't make another context if the window would just be displaying a mostly
  // transparent image.
  const SkBitmap* in_bitmap = image.bitmap();
  for (int y = 0; y < in_bitmap->height(); ++y) {
    for (int x = 0; x < in_bitmap->width(); ++x) {
      if (SkColorGetA(in_bitmap->getColor(x, y)) > kMinAlpha) {
        return true;
      }
    }
  }

  return false;
}

std::unique_ptr<Widget> CreateDragWidget(
    const gfx::Point& root_location,
    const gfx::ImageSkia& image,
    const gfx::Vector2d& drag_widget_offset) {
  auto widget = std::make_unique<Widget>();
  Widget::InitParams params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                            Widget::InitParams::TYPE_DRAG);
  params.accept_events = false;
  params.opacity = Widget::InitParams::WindowOpacity::kTranslucent;

  gfx::Point location = root_location - drag_widget_offset;
  params.bounds = gfx::Rect(location, image.size());
  widget->set_focus_on_creation(false);
  widget->set_frame_type(Widget::FrameType::kForceNative);
  widget->Init(std::move(params));
  widget->GetNativeWindow()->SetName("DragWindow");

  auto image_view = std::make_unique<ImageView>();
  image_view->SetImage(ui::ImageModel::FromImageSkia(image));
  widget->SetContentsView(std::move(image_view));
  widget->Show();
  widget->GetNativeWindow()->layer()->SetFillsBoundsOpaquely(false);
  widget->StackAtTop();

  return widget;
}

// Drops the dragged data if no policy restrictions exist (Data Leak Prevention
// stack uninitialised) or if there are rules allowing the data transfer.
// Otherwise the drag is cancelled.
void DropIfAllowed(const ui::OSExchangeData* drag_data,
                   const aura::client::DragUpdateInfo& drag_info,
                   base::OnceClosure drop_cb) {
  if (ui::DataTransferPolicyController::HasInstance()) {
    ui::DataTransferPolicyController::Get()->DropIfAllowed(
        (drag_data->GetSource() ? std::make_optional<ui::DataTransferEndpoint>(
                                      *drag_data->GetSource())
                                : std::nullopt),
        {drag_info.data_endpoint}, drag_data->GetFilenames(),
        std::move(drop_cb));
  } else {
    std::move(drop_cb).Run();
  }
}

// A callback that runs the drop closure, if there is one, to perform the data
// drop. If this callback is destroyed without running, the |drag_cancel|
// closure will run.
void PerformDrop(aura::client::DragDropDelegate::DropCallback drop_cb,
                 std::unique_ptr<ui::OSExchangeData> data_to_drop,
                 base::ScopedClosureRunner drag_cancel) {
  if (drop_cb) {
    auto output_drag_op = DragOperation::kNone;
    std::move(drop_cb).Run(std::move(data_to_drop), output_drag_op,
                           /*drag_image_layer_owner=*/nullptr);
  }
  std::ignore = drag_cancel.Release();
}

// Returns true for cursor types that DesktopDragDropClientOzone (or its Linux
// subclass) sets for an in-progress drag session.
bool IsDragCursor(ui::mojom::CursorType type) {
  switch (type) {
    case ui::mojom::CursorType::kGrabbing:
    case ui::mojom::CursorType::kDndNone:
    case ui::mojom::CursorType::kDndMove:
    case ui::mojom::CursorType::kDndCopy:
    case ui::mojom::CursorType::kDndLink:
      return true;
    default:
      return false;
  }
}

}  // namespace

DesktopDragDropClientOzone::DragContext::DragContext() = default;

DesktopDragDropClientOzone::DragContext::~DragContext() = default;

DesktopDragDropClientOzone::DesktopDragDropClientOzone(
    aura::Window* root_window,
    ui::WmDragHandler* drag_handler)
    : root_window_(root_window), drag_handler_(drag_handler) {}

// static
base::ScopedClosureRunner
DesktopDragDropClientOzone::ScopedSuppressForWindowMove() {
  ++g_window_move_suppression_count;
  return base::ScopedClosureRunner(base::BindOnce([] {
    CHECK_GT(g_window_move_suppression_count, 0);
    --g_window_move_suppression_count;
  }));
}

// static
bool DesktopDragDropClientOzone::IsDragInProgressOrSuppressedForTesting() {
  return g_is_dragging || g_window_move_suppression_count > 0;
}

DesktopDragDropClientOzone::~DesktopDragDropClientOzone() {
  ResetDragDropTarget();
  observers_.Notify(
      &aura::client::DragDropClientObserver::OnDragDropClientDestroying);
}

DragOperation DesktopDragDropClientOzone::StartDragAndDrop(
    std::unique_ptr<ui::OSExchangeData> data,
    aura::Window* root_window,
    aura::Window* source_window,
    const gfx::Point& root_location,
    int allowed_operations,
    ui::mojom::DragEventSource source) {
  if (!drag_handler_) {
    return DragOperation::kNone;
  }

  // A renderer can send LocalFrameHost::StartDragging at any time, so reject
  // (rather than CHECK) re-entrant drags from a second top-level window, and
  // drags that would latch onto a user's in-progress window-move gesture.
  if (g_is_dragging || g_window_move_suppression_count > 0) {
    return DragOperation::kNone;
  }
  base::AutoReset<bool> drag_scoper(&g_is_dragging, true);

  CHECK(!drag_context_, base::NotFatalUntil::M163);
  drag_context_ = std::make_unique<DragContext>();

  // This object is owned by a DesktopNativeWidgetAura that can be destroyed
  // while this method is on the stack, which would also destroy this object
  // and the windows passed in.  So keep track of whether everything is still
  // alive after each call that may run nested event handlers.
  auto alive = weak_factory_.GetWeakPtr();
  aura::WindowTracker window_tracker({root_window, source_window});

  if (drag_handler_->ShouldReleaseCaptureForDrag(data.get())) {
    aura::Window* capture_window =
        aura::client::GetCaptureClient(root_window)->GetGlobalCaptureWindow();
    if (capture_window) {
      // Releasing capture synchronously dispatches a capture-changed event and
      // notifies capture observers, which may tear down UI, including this
      // object and the windows involved in the drag.
      capture_window->ReleaseCapture();
      if (!alive) {
        return DragOperation::kNone;
      }
      if (!window_tracker.Contains(root_window) ||
          !window_tracker.Contains(source_window)) {
        drag_context_.reset();
        return DragOperation::kNone;
      }
    }
  }

  auto* cursor_client = aura::client::GetCursorClient(root_window);
  auto initial_cursor = source_window->GetHost()->last_cursor();
  if (cursor_client) {
    cursor_client->SetCursor(ui::mojom::CursorType::kGrabbing);
  }

  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformProperties()
           .platform_shows_drag_image) {
    const auto& provider = data->provider();
    gfx::ImageSkia drag_image = provider.GetDragImage();
    if (IsValidDragImage(drag_image)) {
      drag_context_->size = drag_image.size();
      drag_context_->offset = provider.GetDragImageOffset();
      drag_context_->widget =
          CreateDragWidget(root_location, drag_image, drag_context_->offset);
    }
  }

  // Bind a touch drag to the touch that started it. The drag may have been
  // requested asynchronously (e.g. by a renderer), so require that exactly one
  // touch is down, and check after ReleaseCapture(), which may cancel it.
  std::optional<ui::PointerId> touch_id;
  if (source == ui::mojom::DragEventSource::kTouch) {
    const uint32_t touch_ids_down =
        aura::Env::GetInstance()->env_controller()->touch_ids_down();
    if (std::has_single_bit(touch_ids_down)) {
      touch_id = std::countr_zero(touch_ids_down);
    }
  }

  const bool drag_succeeded = drag_handler_->StartDrag(
      *data.get(), allowed_operations, source, touch_id,
      cursor_client ? cursor_client->GetCursor() : gfx::NativeCursor(),
      !source_window->HasCapture(),
      base::BindOnce(&DesktopDragDropClientOzone::OnDragStarted,
                     weak_factory_.GetWeakPtr()),
      base::BindOnce(&DesktopDragDropClientOzone::OnDragFinished,
                     weak_factory_.GetWeakPtr()),
      GetLocationDelegate());

  // The platform owns the pointer during the drag and may consume the button
  // release that ends it (e.g. the X11 drag loop), which would otherwise leave
  // aura::Env reporting the button as held after the drag.  If the release was
  // dispatched, this is a no-op.
  aura::Env::GetInstance()->set_mouse_button_flags(0);

  if (!alive) {
    return DragOperation::kNone;
  }

  if (!drag_succeeded) {
    selected_operation_ = DragOperation::kNone;
    observers_.Notify(&aura::client::DragDropClientObserver::OnDragCancelled);
    if (!alive) {
      return DragOperation::kNone;
    }
  }

  const bool drag_started = drag_context_->started;
  drag_context_.reset();

  if (!drag_started) {
    if (window_tracker.Contains(root_window)) {
      if (auto* post_drag_cursor_client =
              aura::client::GetCursorClient(root_window)) {
        post_drag_cursor_client->SetCursor(initial_cursor);
      }
    }
  } else {
    // Do not restore `initial_cursor`: the drag may have ended over a different
    // view or window whose cursor has already been updated (e.g. on Wayland,
    // where wl_pointer.enter can arrive before the nested drag loop unwinds).
    // Clear any remaining drag cursor, then synthesize a mouse move on
    // whichever window is under the cursor so that it can set its own cursor.
    // The synthesized move is asynchronous and may be skipped, so the drag
    // cursor is cleared unconditionally.
    if (window_tracker.Contains(root_window)) {
      if (auto* post_drag_cursor_client =
              aura::client::GetCursorClient(root_window);
          post_drag_cursor_client &&
          IsDragCursor(post_drag_cursor_client->GetCursor().type())) {
        post_drag_cursor_client->SetCursor(ui::mojom::CursorType::kNull);
      }
    }
    display::Screen* screen = display::Screen::Get();
    gfx::Point cursor_point =
        screen ? screen->GetCursorScreenPoint() : gfx::Point();
    aura::Window* window_under_cursor =
        screen ? screen->GetWindowAtScreenPoint(cursor_point) : nullptr;
    if (window_under_cursor && window_under_cursor->GetHost()) {
      aura::Window* target_root = window_under_cursor->GetRootWindow();
      if (auto* screen_position_client =
              aura::client::GetScreenPositionClient(target_root)) {
        screen_position_client->ConvertPointFromScreen(target_root,
                                                       &cursor_point);
      }
      window_under_cursor->GetHost()->dispatcher()->OnCursorMovedToRootLocation(
          cursor_point);
    }
  }

  return selected_operation_;
}

#if BUILDFLAG(IS_LINUX)
void DesktopDragDropClientOzone::UpdateDragImage(const gfx::ImageSkia& image,
                                                 const gfx::Vector2d& offset) {
  CHECK(drag_handler_, base::NotFatalUntil::M163);
  drag_handler_->UpdateDragImage(image, offset);
}
#endif  // BUILDFLAG(LINUX)

void DesktopDragDropClientOzone::DragCancel() {
  has_pending_drag_update_ = false;
  ResetDragDropTarget();
  selected_operation_ = DragOperation::kNone;

  if (!drag_handler_) {
    return;
  }
  drag_handler_->CancelDrag();
}

bool DesktopDragDropClientOzone::IsDragDropInProgress() {
  return drag_context_ && !drag_context_->finished;
}

void DesktopDragDropClientOzone::AddObserver(
    aura::client::DragDropClientObserver* observer) {
  observers_.AddObserver(observer);
}

void DesktopDragDropClientOzone::RemoveObserver(
    aura::client::DragDropClientObserver* observer) {
  observers_.RemoveObserver(observer);
}

void DesktopDragDropClientOzone::OnDragEnter(const gfx::PointF& location,
                                             int operations,
                                             int modifiers) {
  // Cache received values and wait for |data_to_drop_| to be delivered through
  // OnDragDataAvailable and then propagate drag events to `drag_drop_delegate_`
  // TODO(nickdiego): Check if delegates does/should really require drag data.
  drag_location_ = location;
  available_operations_ = operations;
  modifiers_ = modifiers;
  has_pending_drag_update_ = false;
}

void DesktopDragDropClientOzone::OnDragDataAvailable(
    std::unique_ptr<ui::OSExchangeData> data) {
  CHECK(data, base::NotFatalUntil::M163);
  data_to_drop_ = std::move(data);
  const bool send_drag_update = std::exchange(has_pending_drag_update_, false);
  auto alive = weak_factory_.GetWeakPtr();
  std::unique_ptr<ui::DropTargetEvent> event = UpdateTargetAndCreateDropEvent();
  if (!alive || !data_to_drop_ || !event) {
    return;
  }
  observers_.Notify(&aura::client::DragDropClientObserver::OnDragUpdated,
                    *event);
  if (!alive || !data_to_drop_) {
    return;
  }
  if (send_drag_update && delegate_) {
    current_drag_update_info_ = delegate_->OnDragUpdated(*event);
  }
}

int DesktopDragDropClientOzone::OnDragMotion(const gfx::PointF& location,
                                             int operations,
                                             int modifiers) {
  drag_location_ = location;
  available_operations_ = operations;
  modifiers_ = modifiers;

  // If |data_to_drop_| lacks data, accept copy/move optimistically and record
  // that OnDragUpdated() must be sent once OnDragDataAvailable() arrives.
  if (!data_to_drop_) {
    has_pending_drag_update_ = true;
    return ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_MOVE;
  }

  // Ask the delegate what operation it would accept for the current data.
  int client_operation = ui::DragDropTypes::DRAG_NONE;
  auto event = UpdateTargetAndCreateDropEvent();
  if (event) {
    auto alive = weak_factory_.GetWeakPtr();
    observers_.Notify(&aura::client::DragDropClientObserver::OnDragUpdated,
                      *event);
    if (!alive) {
      return ui::DragDropTypes::DRAG_NONE;
    }
    if (delegate_) {
      current_drag_update_info_ = delegate_->OnDragUpdated(*event);
      client_operation = current_drag_update_info_.drag_operation;
    }
  }
  return client_operation;
}

void DesktopDragDropClientOzone::OnDragDrop(int modifiers) {
  modifiers_ = modifiers;
  auto alive = weak_factory_.GetWeakPtr();
  // Ensure |data_to_drop_| is set, so crashes, such as
  // https://crbug.com/1151836, are avoided.
  if (data_to_drop_) {
    auto event = UpdateTargetAndCreateDropEvent();
    if (delegate_ && event) {
      if (auto drop_cb = delegate_->GetDropCallback(*event)) {
        observers_.Notify(
            &aura::client::DragDropClientObserver::OnDragCompleted, *event);
        if (!alive) {
          return;
        }

        base::ScopedClosureRunner drag_cancel(
            base::BindOnce(&DesktopDragDropClientOzone::DragCancel,
                           weak_factory_.GetWeakPtr()));

        auto* data_to_drop_raw = data_to_drop_.get();
        DropIfAllowed(
            data_to_drop_raw, current_drag_update_info_,
            base::BindOnce(&PerformDrop, std::move(drop_cb),
                           std::move(data_to_drop_), std::move(drag_cancel)));
      }
    }
  }
  if (alive) {
    ResetDragDropTarget(/*send_exit=*/false);
  }
}

void DesktopDragDropClientOzone::OnDragLeave() {
  data_to_drop_.reset();
  has_pending_drag_update_ = false;
  drag_location_ = {};
  available_operations_ = 0;
  modifiers_ = 0;
  ResetDragDropTarget();
}

void DesktopDragDropClientOzone::OnWindowDestroyed(aura::Window* window) {
  CHECK(entered_window_observation_.IsObservingSource(window),
        base::NotFatalUntil::M163);

  entered_window_observation_.Reset();
  delegate_ = nullptr;
  current_drag_update_info_ = aura::client::DragUpdateInfo();
}

ui::WmDragHandler::LocationDelegate*
DesktopDragDropClientOzone::GetLocationDelegate() {
  return nullptr;
}

void DesktopDragDropClientOzone::OnDragStarted() {
  if (drag_context_) {
    drag_context_->started = true;
  }
  observers_.Notify(&aura::client::DragDropClientObserver::OnDragStarted);
}

void DesktopDragDropClientOzone::OnDragFinished(DragOperation operation) {
  if (drag_context_) {
    drag_context_->finished = true;
  }
  selected_operation_ = operation;
  observers_.Notify(&aura::client::DragDropClientObserver::OnDropCompleted,
                    operation);
}

std::unique_ptr<ui::DropTargetEvent>
DesktopDragDropClientOzone::UpdateTargetAndCreateDropEvent() {
  CHECK(data_to_drop_, base::NotFatalUntil::M163);

  aura::Window* window = root_window_->GetEventHandlerForPoint(
      gfx::ToFlooredPoint(drag_location_));

  if (!window || wm::GetModalTransient(window)) {
    ResetDragDropTarget();
    return nullptr;
  }

  auto* new_delegate = aura::client::GetDragDropDelegate(window);
  const bool delegate_has_changed = (new_delegate != delegate_);
  if (delegate_has_changed) {
    ResetDragDropTarget();
    delegate_ = new_delegate;
    entered_window_observation_.Observe(window);
  }

  if (!delegate_) {
    return nullptr;
  }

  gfx::PointF target_location(drag_location_);
  aura::Window::ConvertPointToTarget(root_window_, window, &target_location);

  auto event = std::make_unique<ui::DropTargetEvent>(
      *data_to_drop_, target_location, gfx::PointF(drag_location_),
      available_operations_);
  event->SetFlags(modifiers_);
  if (delegate_has_changed) {
    delegate_->OnDragEntered(*event);
  }
  return event;
}

void DesktopDragDropClientOzone::ResetDragDropTarget(bool send_exit) {
  if (delegate_) {
    if (send_exit) {
      delegate_->OnDragExited();
    }
    delegate_ = nullptr;
  }
  entered_window_observation_.Reset();
}

}  // namespace views
