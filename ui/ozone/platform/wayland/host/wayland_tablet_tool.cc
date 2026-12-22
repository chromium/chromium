// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/wayland_tablet_tool.h"

#include <cursor-shape-v1-client-protocol.h>
#include <linux/input-event-codes.h>
#include <tablet-unstable-v2-client-protocol.h>

#include <cmath>

#include "ui/base/cursor/mojom/cursor_type.mojom.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/point.h"
#include "ui/ozone/common/bitmap_cursor.h"
#include "ui/ozone/platform/wayland/common/wayland_util.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_cursor_shape.h"
#include "ui/ozone/platform/wayland/host/wayland_serial_tracker.h"
#include "ui/ozone/platform/wayland/host/wayland_tablet_seat.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"

namespace ui {

namespace {

EventPointerType ToolToPointerType(uint32_t tool_type) {
  switch (tool_type) {
    case ZWP_TABLET_TOOL_V2_TYPE_PEN:
      return EventPointerType::kPen;
    case ZWP_TABLET_TOOL_V2_TYPE_ERASER:
      return EventPointerType::kEraser;
    case ZWP_TABLET_TOOL_V2_TYPE_BRUSH:
    case ZWP_TABLET_TOOL_V2_TYPE_PENCIL:
    case ZWP_TABLET_TOOL_V2_TYPE_AIRBRUSH:
      return EventPointerType::kPen;
    case ZWP_TABLET_TOOL_V2_TYPE_MOUSE:
      return EventPointerType::kMouse;
    case ZWP_TABLET_TOOL_V2_TYPE_LENS:
      return EventPointerType::kMouse;
    case ZWP_TABLET_TOOL_V2_TYPE_FINGER:
      return EventPointerType::kTouch;
    default:
      return EventPointerType::kUnknown;
  }
}

EventFlags ButtonToEventFlags(uint32_t button) {
  switch (button) {
    case BTN_TOUCH:
      return EF_LEFT_MOUSE_BUTTON;
    case BTN_STYLUS:
      return EF_MIDDLE_MOUSE_BUTTON;
    case BTN_STYLUS2:
      return EF_RIGHT_MOUSE_BUTTON;
    default:
      return 0;
  }
}

}  // namespace

WaylandTabletTool::FrameData::FrameData() = default;

WaylandTabletTool::FrameData::~FrameData() = default;

WaylandTabletTool::WaylandTabletTool(zwp_tablet_tool_v2* tool,
                                     WaylandTabletSeat* seat,
                                     WaylandConnection* connection,
                                     Delegate* delegate)
    : connection_(connection), seat_(seat), delegate_(delegate), tool_(tool) {
  static constexpr zwp_tablet_tool_v2_listener kListener = {
      .type = &Type,
      .hardware_serial = &HardwareSerial,
      .hardware_id_wacom = &HardwareIdWacom,
      .capability = &Capability,
      .done = &Done,
      .removed = &Removed,
      .proximity_in = &ProximityIn,
      .proximity_out = &ProximityOut,
      .down = &Down,
      .up = &Up,
      .motion = &Motion,
      .pressure = &Pressure,
      .distance = &Distance,
      .tilt = &Tilt,
      .rotation = &Rotation,
      .slider = &Slider,
      .wheel = &Wheel,
      .button = &Button,
      .frame = &Frame,
  };
  zwp_tablet_tool_v2_add_listener(tool_.get(), &kListener, this);
}

WaylandTabletTool::~WaylandTabletTool() = default;

void WaylandTabletTool::SetCursor(BitmapCursor* cursor) {
  if (!proximity_serial_) {
    return;
  }

  // As in WaylandWindow::UpdateCursorShape(), a custom cursor without a bitmap
  // hides the cursor rather than leave the previous one.
  if (cursor && (cursor->type() == mojom::CursorType::kNone ||
                 (cursor->type() == mojom::CursorType::kCustom &&
                  cursor->bitmaps().empty()))) {
    if (cursor_) {
      // Also detaches the buffer from the cursor surface and flushes.
      cursor_->UpdateBitmap({}, gfx::Point(), 1);
    } else {
      zwp_tablet_tool_v2_set_cursor(tool_.get(), *proximity_serial_, nullptr, 0,
                                    0);
    }
    return;
  }

  // As with wl_pointer, prefer the compositor's cursor shapes.
  std::optional<uint32_t> shape;
  if (cursor) {
    shape = WaylandCursorShape::ShapeFromType(cursor->type());
  }
  if (cursor_shape_device_ && (shape || !cursor)) {
    wp_cursor_shape_device_v1_set_shape(
        cursor_shape_device_.get(), *proximity_serial_,
        shape.value_or(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT));
    return;
  }
  if (!cursor) {
    return;
  }
  if (!cursor->platform_data() && cursor->bitmaps().empty()) {
    if (cursor_shape_device_) {
      wp_cursor_shape_device_v1_set_shape(
          cursor_shape_device_.get(), *proximity_serial_,
          WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    }
    return;
  }

  // Otherwise, draw the cursor on a surface of the tool's own. Round the scale
  // up, as wl_surface.set_buffer_scale accepts only integers.
  if (!cursor_) {
    cursor_ = std::make_unique<WaylandCursor>(this, connection_);
  }
  const int buffer_scale = std::ceil(cursor->cursor_image_scale_factor());
  if (cursor->platform_data()) {
    cursor_->SetStaticPlatformShape(
        static_cast<wl_cursor*>(cursor->platform_data()), buffer_scale);
  } else {
    // Translate physical pixels to DIPs.
    gfx::Point hotspot_in_dips = gfx::ScaleToRoundedPoint(
        cursor->hotspot(), 1.0f / cursor->cursor_image_scale_factor());
    cursor_->UpdateBitmap(cursor->bitmaps(), hotspot_in_dips, buffer_scale);
  }
}

std::optional<uint32_t> WaylandTabletTool::GetCursorSerial() const {
  return proximity_serial_;
}

void WaylandTabletTool::SetCursorSurface(uint32_t serial,
                                         wl_surface* surface,
                                         int32_t hotspot_x_dip,
                                         int32_t hotspot_y_dip) {
  zwp_tablet_tool_v2_set_cursor(tool_.get(), serial, surface, hotspot_x_dip,
                                hotspot_y_dip);
}

void WaylandTabletTool::DispatchBufferedEvents() {
  if (frame_data_.proximity_in && frame_data_.proximity_target.get()) {
    delegate_->OnTabletToolProximityIn(
        frame_data_.proximity_target.get(),
        frame_data_.location.value_or(gfx::PointF()),
        frame_data_.pointer_details, frame_data_.timestamp);
  }

  if (frame_data_.down) {
    delegate_->OnTabletToolButton(EF_LEFT_MOUSE_BUTTON, true,
                                  frame_data_.pointer_details,
                                  frame_data_.timestamp);
  }
  if (frame_data_.up) {
    delegate_->OnTabletToolButton(EF_LEFT_MOUSE_BUTTON, false,
                                  frame_data_.pointer_details,
                                  frame_data_.timestamp);
  }

  for (const auto& button_state : frame_data_.button_states) {
    delegate_->OnTabletToolButton(button_state.first, button_state.second,
                                  frame_data_.pointer_details,
                                  frame_data_.timestamp);
  }

  if (frame_data_.location) {
    delegate_->OnTabletToolMotion(*frame_data_.location,
                                  frame_data_.pointer_details,
                                  frame_data_.timestamp);
  }

  if (frame_data_.proximity_out) {
    delegate_->OnTabletToolProximityOut(frame_data_.pointer_details,
                                        frame_data_.timestamp);
  }
}

void WaylandTabletTool::ResetFrameData() {
  // Tablet tool axes are sticky: the compositor sends an axis event only when
  // the value changes, so the last known details must survive the frame reset.
  PointerDetails details = frame_data_.pointer_details;
  frame_data_ = FrameData();
  frame_data_.pointer_details = details;
}

// static
void WaylandTabletTool::Type(void* data,
                             zwp_tablet_tool_v2* tool,
                             uint32_t tool_type) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  self->pointer_type_ = ToolToPointerType(tool_type);
  self->frame_data_.pointer_details.pointer_type = self->pointer_type_;
}

// static
void WaylandTabletTool::HardwareSerial(void* data,
                                       zwp_tablet_tool_v2* tool,
                                       uint32_t serial_hi,
                                       uint32_t serial_lo) {
  // Not used.
}

// static
void WaylandTabletTool::HardwareIdWacom(void* data,
                                        zwp_tablet_tool_v2* tool,
                                        uint32_t id_hi,
                                        uint32_t id_lo) {
  // Not used.
}

// static
void WaylandTabletTool::Capability(void* data,
                                   zwp_tablet_tool_v2* tool,
                                   uint32_t capability) {
  // We handle all capabilities by default.
}

// static
void WaylandTabletTool::Done(void* data, zwp_tablet_tool_v2* tool) {
  // All static info received.
}

// static
void WaylandTabletTool::Removed(void* data, zwp_tablet_tool_v2* tool) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  self->seat_->OnToolRemoved(self);
}

// static
void WaylandTabletTool::ProximityIn(void* data,
                                    zwp_tablet_tool_v2* tool,
                                    uint32_t serial,
                                    zwp_tablet_v2* tablet,
                                    wl_surface* surface) {
  auto* self = static_cast<WaylandTabletTool*>(data);

  // A tool entering proximity begins a new interaction, so axis state persisted
  // from the previous one must not leak into it. proximity_in is the first
  // event in its frame, so a same-frame axis event still takes effect.
  self->frame_data_.pointer_details = PointerDetails();
  self->frame_data_.pointer_details.pointer_type = self->pointer_type_;

  if (!self->cursor_shape_device_) {
    if (auto* shape = self->connection_->wayland_cursor_shape()) {
      self->cursor_shape_device_ =
          shape->CreateTabletToolShapeDevice(self->tool_.get());
    }
  }

  WaylandWindow* window =
      surface ? wl::RootWindowFromWlSurface(surface) : nullptr;
  self->proximity_serial_ = serial;
  self->focused_window_ =
      window ? window->AsWeakPtr() : base::WeakPtr<WaylandWindow>();

  // The window updates the cursors of the tools in proximity whenever its
  // cursor changes, but the tool still needs the window's current cursor.
  self->SetCursor(window ? window->GetLoadedCursor().get() : nullptr);

  if (!window) {
    return;
  }

  self->connection_->serial_tracker().UpdateSerial(wl::SerialType::kMousePress,
                                                   serial);
  self->frame_data_.proximity_in = true;
  self->frame_data_.proximity_out = false;
  self->frame_data_.proximity_target = window->AsWeakPtr();
}

// static
void WaylandTabletTool::ProximityOut(void* data, zwp_tablet_tool_v2* tool) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  self->proximity_serial_.reset();
  self->focused_window_.reset();
  self->frame_data_.proximity_out = true;
  self->frame_data_.proximity_in = false;
}

// static
void WaylandTabletTool::Down(void* data,
                             zwp_tablet_tool_v2* tool,
                             uint32_t serial) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  self->connection_->serial_tracker().UpdateSerial(wl::SerialType::kMousePress,
                                                   serial);
  self->frame_data_.down = true;
  self->frame_data_.up = false;
}

// static
void WaylandTabletTool::Up(void* data, zwp_tablet_tool_v2* tool) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  self->frame_data_.up = true;
  self->frame_data_.down = false;
  // The tip is no longer in contact, so force is zero for the remainder of this
  // frame. Without this, a persisted force would survive into the release event
  // if the compositor omits a pressure event from the frame carrying `up`.
  self->frame_data_.pointer_details.force = 0.0f;
}

// static
void WaylandTabletTool::Motion(void* data,
                               zwp_tablet_tool_v2* tool,
                               wl_fixed_t x,
                               wl_fixed_t y) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  self->frame_data_.location =
      gfx::PointF(wl_fixed_to_double(x), wl_fixed_to_double(y));
}

// static
void WaylandTabletTool::Pressure(void* data,
                                 zwp_tablet_tool_v2* tool,
                                 uint32_t pressure) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  self->frame_data_.pointer_details.force =
      static_cast<float>(pressure) / 65535.f;
}

// static
void WaylandTabletTool::Distance(void* data,
                                 zwp_tablet_tool_v2* tool,
                                 uint32_t distance) {
  // Distance is not currently part of PointerDetails.
}

// static
void WaylandTabletTool::Tilt(void* data,
                             zwp_tablet_tool_v2* tool,
                             wl_fixed_t tilt_x,
                             wl_fixed_t tilt_y) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  self->frame_data_.pointer_details.tilt_x = wl_fixed_to_double(tilt_x);
  self->frame_data_.pointer_details.tilt_y = wl_fixed_to_double(tilt_y);
}

// static
void WaylandTabletTool::Rotation(void* data,
                                 zwp_tablet_tool_v2* tool,
                                 wl_fixed_t degrees) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  self->frame_data_.pointer_details.twist = wl_fixed_to_double(degrees);
}

// static
void WaylandTabletTool::Slider(void* data,
                               zwp_tablet_tool_v2* tool,
                               int32_t position) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  // Tangential pressure is in [-1, 1].
  self->frame_data_.pointer_details.tangential_pressure =
      static_cast<float>(position) / 32767.f;
}

// static
void WaylandTabletTool::Wheel(void* data,
                              zwp_tablet_tool_v2* tool,
                              wl_fixed_t degrees,
                              int32_t clicks) {
  // Not implemented, wheel on tablet tool is rare.
}

// static
void WaylandTabletTool::Button(void* data,
                               zwp_tablet_tool_v2* tool,
                               uint32_t serial,
                               uint32_t button,
                               uint32_t state) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  if (int changed_button = ButtonToEventFlags(button)) {
    self->connection_->serial_tracker().UpdateSerial(
        wl::SerialType::kMousePress, serial);
    self->frame_data_.button_states.emplace_back(
        changed_button, state == ZWP_TABLET_TOOL_V2_BUTTON_STATE_PRESSED);
  }
}

// static
void WaylandTabletTool::Frame(void* data,
                              zwp_tablet_tool_v2* tool,
                              uint32_t time) {
  auto* self = static_cast<WaylandTabletTool*>(data);
  self->frame_data_.pointer_details.pointer_type = self->pointer_type_;
  self->frame_data_.timestamp = wl::EventMillisecondsToTimeTicks(time);
  self->DispatchBufferedEvents();
  self->ResetFrameData();
}

}  // namespace ui
