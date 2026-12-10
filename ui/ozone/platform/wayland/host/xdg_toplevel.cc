// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/xdg_toplevel.h"

#include <xdg-decoration-unstable-v1-client-protocol.h>
#include <xdg-dialog-v1-client-protocol.h>
#include <xdg-shell-client-protocol.h>
#include <xdg-toplevel-icon-v1-client-protocol.h>

#include <algorithm>
#include <optional>

#include "base/bit_cast.h"
#include "base/check.h"
#include "base/logging.h"
#include "base/not_fatal_until.h"
#include "base/notimplemented.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/hit_test.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image_skia_rep_default.h"
#include "ui/ozone/common/features.h"
#include "ui/ozone/platform/wayland/common/wayland_object.h"
#include "ui/ozone/platform/wayland/common/wayland_util.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_output.h"
#include "ui/ozone/platform/wayland/host/wayland_output_manager.h"
#include "ui/ozone/platform/wayland/host/wayland_seat.h"
#include "ui/ozone/platform/wayland/host/wayland_serial_tracker.h"
#include "ui/ozone/platform/wayland/host/wayland_shm_buffer.h"
#include "ui/ozone/platform/wayland/host/wayland_toplevel_window.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"
#include "ui/ozone/platform/wayland/host/xdg_foreign_wrapper.h"
#include "ui/ozone/platform/wayland/host/xdg_surface.h"

namespace ui {

namespace {

static_assert(sizeof(uint32_t) == sizeof(float),
              "Sizes much match for reinterpret cast to be meaningful");

uint32_t ToInt32(XdgToplevel::DecorationMode mode) {
  switch (mode) {
    case XdgToplevel::DecorationMode::kClientSide:
      return ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
    case XdgToplevel::DecorationMode::kServerSide:
      return ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
  }
}

std::optional<wl::Serial> GetSerialForMoveResize(
    WaylandConnection* connection) {
  return connection->serial_tracker().GetSerial({wl::SerialType::kTouchPress,
                                                 wl::SerialType::kMousePress,
                                                 wl::SerialType::kKeyPress});
}

bool CheckIfWlArrayHasValue(struct wl_array* wl_array, uint32_t value) {
  // wl_array_for_each has a bug in upstream. It tries to assign void* to
  // uint32_t *, which is not allowed in C++. Explicit cast should be
  // performed. In other words, one just cannot assign void * to other pointer
  // type implicitly in C++ as in C. We can't modify wayland-util.h, because
  // it is fetched with gclient sync. Thus, use own loop.

  // SAFETY: Wayland ensures that `wl_array->data` and `wl_array->size`
  // correspond to a valid buffer. The contents are additionally
  // guaranteed to be sufficiently aligned for `uint32_t` because
  // `wl_array` contents are always allocated with `malloc`.
  auto span =
      UNSAFE_BUFFERS(base::span(reinterpret_cast<uint32_t*>(wl_array->data),
                                wl_array->size / sizeof(uint32_t)));
  return std::ranges::contains(span, value);
}

}  // namespace

XdgToplevel::XdgToplevel(std::unique_ptr<XdgSurface> xdg_surface)
    : xdg_surface_(std::move(xdg_surface)) {
  CHECK(xdg_surface_);
}

XdgToplevel::~XdgToplevel() {
  // The export is only valid while the toplevel exists, as compositors revoke
  // it when the surface is unmapped.
  if (auto* xdg_foreign = connection()->xdg_foreign()) {
    xdg_foreign->ClearExportedSurface(window()->AsWaylandToplevelWindow());
  }
}

bool XdgToplevel::Initialize() {
  if (!xdg_surface_) {
    return false;
  }

  xdg_toplevel_.reset(xdg_surface_get_toplevel(xdg_surface()));
  if (!xdg_toplevel_) {
    LOG(ERROR) << "Failed to create xdg_toplevel";
    return false;
  }
  connection()->window_manager()->NotifyWindowRoleAssigned(window());

  static constexpr xdg_toplevel_listener kXdgToplevelListener = {
      .configure = &OnToplevelConfigure,
      .close = &OnToplevelClose,
      // Since v4
      .configure_bounds = &OnConfigureBounds,
      // Since v5
      .wm_capabilities = &OnWmCapabilities,
  };
  xdg_toplevel_add_listener(xdg_toplevel_.get(), &kXdgToplevelListener, this);

  InitializeXdgDecoration();

  return true;
}

void XdgToplevel::SetMaximized() {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  xdg_toplevel_set_maximized(xdg_toplevel_.get());
}

void XdgToplevel::UnSetMaximized() {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  xdg_toplevel_unset_maximized(xdg_toplevel_.get());
}

void XdgToplevel::SetFullscreen(WaylandOutput* wayland_output) {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  xdg_toplevel_set_fullscreen(
      xdg_toplevel_.get(),
      wayland_output ? wayland_output->get_output() : nullptr);
}

void XdgToplevel::UnSetFullscreen() {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  xdg_toplevel_unset_fullscreen(xdg_toplevel_.get());
}

void XdgToplevel::SetMinimized() {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  xdg_toplevel_set_minimized(xdg_toplevel_.get());
}

void XdgToplevel::SurfaceMove(WaylandConnection* connection) {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  if (auto serial = GetSerialForMoveResize(connection)) {
    xdg_toplevel_move(xdg_toplevel_.get(), connection->seat()->wl_object(),
                      serial->value);
  }
}

void XdgToplevel::SurfaceResize(WaylandConnection* connection,
                                uint32_t hittest) {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  if (auto serial = GetSerialForMoveResize(connection)) {
    xdg_toplevel_resize(xdg_toplevel_.get(), connection->seat()->wl_object(),
                        serial->value, wl::IdentifyDirection(hittest));
  }
}

void XdgToplevel::SetTitle(const std::u16string& title) {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);

  // TODO(crbug.com/40785817): find a better way to handle long titles, or
  // change this logic completely (and at the platform-agnostic level) because a
  // title that long does not make any sense.
  //
  // A long title may exceed the maximum size of the Wayland event sent below
  // upon calling xdg_toplevel_set_title(), which results in a fatal Wayland
  // communication error and termination of the process.  4096 bytes is the
  // limit for the size of the entire message; here we set 4000 as the maximum
  // length of the string so it would fit the message with some margin.  The
  // string is truncated at a character boundary because compositors may reject
  // titles that are not valid UTF-8.
  constexpr size_t kMaxLength = 4000;
  std::string utf8_title = base::UTF16ToUTF8(title);
  if (utf8_title.size() > kMaxLength) {
    utf8_title.resize(
        base::TruncateUTF8ToByteSize(utf8_title, kMaxLength).size());
  }
  xdg_toplevel_set_title(xdg_toplevel_.get(), utf8_title.c_str());
}

void XdgToplevel::SetParent(XdgToplevel& parent) {
  CHECK(xdg_toplevel_);
  xdg_toplevel_set_parent(xdg_toplevel_.get(), parent.wl_object());
}

void XdgToplevel::SetWindowGeometry(const gfx::Rect& bounds) {
  xdg_surface_->SetWindowGeometry(bounds);
}

void XdgToplevel::SetMinSize(int32_t width, int32_t height) {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  xdg_toplevel_set_min_size(xdg_toplevel_.get(), width, height);
}

void XdgToplevel::SetMaxSize(int32_t width, int32_t height) {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  xdg_toplevel_set_max_size(xdg_toplevel_.get(), width, height);
}

void XdgToplevel::SetAppId(const std::string& app_id) {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  xdg_toplevel_set_app_id(xdg_toplevel_.get(), app_id.c_str());
}

void XdgToplevel::ShowWindowMenu(WaylandConnection* connection,
                                 const gfx::Point& point) {
  CHECK(xdg_toplevel_, base::NotFatalUntil::M163);
  if (auto serial = GetSerialForMoveResize(connection)) {
    xdg_toplevel_show_window_menu(xdg_toplevel_.get(),
                                  connection->seat()->wl_object(),
                                  serial->value, point.x(), point.y());
  }
}

void XdgToplevel::SetDecoration(DecorationMode decoration) {
  SetTopLevelDecorationMode(decoration);
}

void XdgToplevel::AckConfigure(uint32_t serial) {
  CHECK(xdg_surface_, base::NotFatalUntil::M163);
  xdg_surface_->AckConfigure(serial);
}

bool XdgToplevel::IsConfigured() {
  CHECK(xdg_surface_, base::NotFatalUntil::M163);
  return xdg_surface_->IsConfigured();
}

// static
void XdgToplevel::OnToplevelConfigure(void* data,
                                      xdg_toplevel* toplevel,
                                      int32_t width,
                                      int32_t height,
                                      wl_array* states) {
  auto* self = static_cast<XdgToplevel*>(data);
  CHECK(self, base::NotFatalUntil::M163);

  WaylandWindow::WindowStates window_states;
  window_states.is_maximized =
      CheckIfWlArrayHasValue(states, XDG_TOPLEVEL_STATE_MAXIMIZED);
  window_states.is_fullscreen =
      CheckIfWlArrayHasValue(states, XDG_TOPLEVEL_STATE_FULLSCREEN);
  window_states.is_activated =
      CheckIfWlArrayHasValue(states, XDG_TOPLEVEL_STATE_ACTIVATED);
  window_states.is_resizing =
      CheckIfWlArrayHasValue(states, XDG_TOPLEVEL_STATE_RESIZING);

  if (xdg_toplevel_get_version(toplevel) >=
      XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION) {
    window_states.is_suspended =
        CheckIfWlArrayHasValue(states, XDG_TOPLEVEL_STATE_SUSPENDED);
  }
  if (xdg_toplevel_get_version(toplevel) >=
      XDG_TOPLEVEL_STATE_TILED_LEFT_SINCE_VERSION) {
    // All four tiled states have the same since version, so it is enough to
    // check only one.
    window_states.tiled_edges = {
        .left = CheckIfWlArrayHasValue(states, XDG_TOPLEVEL_STATE_TILED_LEFT),
        .right = CheckIfWlArrayHasValue(states, XDG_TOPLEVEL_STATE_TILED_RIGHT),
        .top = CheckIfWlArrayHasValue(states, XDG_TOPLEVEL_STATE_TILED_TOP),
        .bottom =
            CheckIfWlArrayHasValue(states, XDG_TOPLEVEL_STATE_TILED_BOTTOM)};
  }

  self->window()->HandleToplevelConfigure(width, height, window_states);
}

// static
void XdgToplevel::OnToplevelClose(void* data, xdg_toplevel* toplevel) {
  auto* self = static_cast<XdgToplevel*>(data);
  CHECK(self, base::NotFatalUntil::M163);
  self->window()->OnCloseRequest();
}

// static
void XdgToplevel::OnConfigureBounds(void* data,
                                    xdg_toplevel* toplevel,
                                    int32_t width,
                                    int32_t height) {
  NOTIMPLEMENTED_LOG_ONCE();
}

// static
void XdgToplevel::OnWmCapabilities(void* data,
                                   xdg_toplevel* toplevel,
                                   wl_array* capabilities) {
  auto* self = static_cast<XdgToplevel*>(data);
  CHECK(self, base::NotFatalUntil::M163);
  WindowManagerCapabilities wm_capabilities{
      .window_menu = CheckIfWlArrayHasValue(
          capabilities, XDG_TOPLEVEL_WM_CAPABILITIES_WINDOW_MENU),
      .maximize = CheckIfWlArrayHasValue(capabilities,
                                         XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE),
      .fullscreen = CheckIfWlArrayHasValue(
          capabilities, XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN),
      .minimize = CheckIfWlArrayHasValue(capabilities,
                                         XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE),
  };
  if (auto* toplevel_window = self->window()->AsWaylandToplevelWindow()) {
    toplevel_window->HandleToplevelWmCapabilities(wm_capabilities);
  }
}

// static
void XdgToplevel::OnDecorationConfigure(void* data,
                                        zxdg_toplevel_decoration_v1* decoration,
                                        uint32_t mode) {
  auto* self = static_cast<XdgToplevel*>(data);
  CHECK(self, base::NotFatalUntil::M163);
  self->window()->AsWaylandToplevelWindow()->OnDecorationModeConfigured(
      mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

void XdgToplevel::SetTopLevelDecorationMode(DecorationMode requested_mode) {
  // Always send the request, even if the compositor already uses the
  // requested mode. The compositor responds with an xdg_surface.configure,
  // which is needed to update the window bounds and geometry for the new
  // frame insets.
  // Callers only request a mode when the frame type changes.
  if (!zxdg_toplevel_decoration_) {
    return;
  }

  zxdg_toplevel_decoration_v1_set_mode(zxdg_toplevel_decoration_.get(),
                                       ToInt32(requested_mode));
}

void XdgToplevel::InitializeXdgDecoration() {
  if (connection()->xdg_decoration_manager_v1()) {
    CHECK(!zxdg_toplevel_decoration_, base::NotFatalUntil::M163);
    zxdg_toplevel_decoration_.reset(
        zxdg_decoration_manager_v1_get_toplevel_decoration(
            connection()->xdg_decoration_manager_v1(), xdg_toplevel_.get()));

    static constexpr zxdg_toplevel_decoration_v1_listener
        kToplevelDecorationListener = {
            .configure = &OnDecorationConfigure,
        };
    zxdg_toplevel_decoration_v1_add_listener(
        zxdg_toplevel_decoration_.get(), &kToplevelDecorationListener, this);
  }
}

wl::Object<wl_region> XdgToplevel::CreateAndAddRegion(
    const std::vector<gfx::Rect>& shape) {
  wl::Object<wl_region> region(
      wl_compositor_create_region(connection()->compositor()));

  for (const auto& rect : shape) {
    wl_region_add(region.get(), rect.x(), rect.y(), rect.width(),
                  rect.height());
  }

  return region;
}

void XdgToplevel::SetSystemModal(bool modal) {
  CHECK(xdg_toplevel_);
  if (!modal) {
    if (xdg_dialog_v1_) {
      xdg_dialog_v1_unset_modal(xdg_dialog_v1_.get());
    }
    return;
  }
  if (!xdg_dialog_v1_) {
    if (!connection()->xdg_wm_dialog()) {
      return;
    }
    xdg_dialog_v1_.reset(xdg_wm_dialog_v1_get_xdg_dialog(
        connection()->xdg_wm_dialog(), xdg_toplevel_.get()));
  }
  if (xdg_dialog_v1_) {
    xdg_dialog_v1_set_modal(xdg_dialog_v1_.get());
  }
}

void XdgToplevel::SetIcon(const gfx::ImageSkia& icon) {
  auto* manager = connection()->toplevel_icon_manager_v1();
  if (!manager) {
    return;
  }

  if (icon.isNull()) {
    xdg_toplevel_icon_manager_v1_set_icon(manager, xdg_toplevel_.get(),
                                          nullptr);
    return;
  }

  std::vector<std::pair<WaylandShmBuffer, float>> buffers;
  auto* xdg_icon = xdg_toplevel_icon_manager_v1_create_icon(manager);
  for (const auto& rep : icon.image_reps()) {
    const auto& bitmap = rep.GetBitmap();
    gfx::Size image_size = gfx::SkISizeToSize(bitmap.dimensions());
    if (image_size.IsEmpty()) {
      continue;
    }

    const SkBitmap* bitmap_to_draw = &bitmap;
    SkBitmap square_bitmap;
    if (image_size.width() != image_size.height()) {
      // The toplevel icon protocol requires square icons. Pad the icon with
      // transparent pixels.
      int size = std::max(image_size.width(), image_size.height());
      square_bitmap.allocN32Pixels(size, size);
      square_bitmap.eraseColor(SK_ColorTRANSPARENT);
      square_bitmap.writePixels(bitmap.pixmap(),
                                (size - image_size.width()) / 2,
                                (size - image_size.height()) / 2);

      bitmap_to_draw = &square_bitmap;
      image_size = gfx::Size(size, size);
    }

    WaylandShmBuffer buffer(connection()->buffer_factory(), image_size);
    if (!buffer.IsValid()) {
      LOG(ERROR) << "Failed to create SHM buffer for icon Bitmap.";
      return;
    }

    wl::DrawBitmap(*bitmap_to_draw, &buffer);
    buffers.emplace_back(std::move(buffer), rep.scale());
  }
  for (const auto& [buffer, scale] : buffers) {
    xdg_toplevel_icon_v1_add_buffer(xdg_icon, buffer.get(), scale);
  }
  xdg_toplevel_icon_manager_v1_set_icon(manager, xdg_toplevel_.get(), xdg_icon);
  xdg_toplevel_icon_v1_destroy(xdg_icon);
}

}  // namespace ui
