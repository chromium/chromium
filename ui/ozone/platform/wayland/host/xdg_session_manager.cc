// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/xdg_session_manager.h"

#include <xdg-session-management-v1-client-protocol.h>
#include <xx-session-management-v1-client-protocol.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <string>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/logging.h"
#include "base/strings/stringprintf.h"
#include "ui/ozone/platform/wayland/common/wayland_object.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_toplevel_window.h"
#include "ui/ozone/platform/wayland/host/xdg_session.h"
#include "ui/ozone/platform/wayland/host/xdg_toplevel.h"
#include "ui/ozone/public/platform_session_manager.h"

namespace ui {

namespace {

constexpr uint32_t kMaxVersion = 1;

}  // namespace

// static
void XdgSessionManager::Instantiate(WaylandConnection* connection,
                                    wl_registry* registry,
                                    uint32_t name,
                                    const std::string& interface,
                                    uint32_t version) {
  const bool is_xdg = interface == kInterfaceName;
  CHECK(is_xdg || interface == kInterfaceNameXx)
      << "Unexpected interface \"" << interface << "\"";

  // Prefer the stable protocol when both globals are advertised. Sessions are
  // only requested after the globals are bound, so replacing the experimental
  // manager is safe while it has no sessions.
  if (auto& existing = connection->session_manager_;
      existing &&
      (!is_xdg || existing->manager_ || !existing->sessions_.empty())) {
    return;
  }

  const uint32_t bind_version = std::min(version, kMaxVersion);
  if (is_xdg) {
    if (auto instance =
            wl::Bind<::xdg_session_manager_v1>(registry, name, bind_version)) {
      connection->session_manager_ =
          std::make_unique<XdgSessionManager>(std::move(instance), connection);
      return;
    }
  } else if (auto instance = wl::Bind<::xx_session_manager_v1>(registry, name,
                                                               bind_version)) {
    connection->session_manager_ =
        std::make_unique<XdgSessionManager>(std::move(instance), connection);
    return;
  }
  LOG(ERROR) << "Failed to bind " << interface;
}

// XdgSessionManager:

XdgSessionManager::XdgSessionManager(wl::Object<xdg_session_manager_v1> manager,
                                     WaylandConnection* connection)
    : connection_(connection), manager_(std::move(manager)) {}

XdgSessionManager::XdgSessionManager(wl::Object<xx_session_manager_v1> manager,
                                     WaylandConnection* connection)
    : connection_(connection), xx_manager_(std::move(manager)) {}

XdgSessionManager::~XdgSessionManager() = default;

std::optional<std::string> XdgSessionManager::CreateSession() {
  auto session = GetSessionObject({}, /*recover=*/false);
  if (session->state() != XdgSession::State::kCreated) {
    return std::nullopt;
  }
  auto id = session->id();
  sessions_.push_back(std::move(session));
  return id;
}

std::optional<std::string> XdgSessionManager::RestoreSession(
    const std::string& session_id,
    RestoreReason reason) {
  CHECK(!session_id.empty());
  if (auto* existing_session = GetSession(session_id)) {
    return existing_session->id();
  }

  auto session = GetSessionObject(
      session_id, reason == PlatformSessionManager::RestoreReason::kPostCrash);

  // If the compositor did not have `session_id`, it created a fresh empty
  // session instead; use it directly.
  if (session->state() == XdgSession::State::kCreated) {
    auto id = session->id();
    sessions_.push_back(std::move(session));
    return id;
  }
  if (session->state() != XdgSession::State::kRestored) {
    return std::nullopt;
  }

  // Create a fresh empty session for adding windows in this browser launch,
  // while keeping the restored session for restore_toplevel requests. This
  // avoids name_in_use protocol errors if Local State rolled back and
  // SessionIdGenerator reuses a window ID already persisted in the old session.
  auto fresh_session = GetSessionObject({}, /*recover=*/false);
  if (fresh_session->state() != XdgSession::State::kCreated) {
    return std::nullopt;
  }
  fresh_session->SetRestoreSession(std::move(session));
  auto id = fresh_session->id();
  sessions_.push_back(std::move(fresh_session));
  return id;
}

void XdgSessionManager::RemoveWindow(const std::string& session_id,
                                     const int32_t window_id) {
  if (auto* session = GetSession(session_id)) {
    session->RemoveToplevel(window_id);
    return;
  }
  DLOG(WARNING) << "No session found for id=" << session_id;
}

XdgSession* XdgSessionManager::GetSession(const std::string& session_id) const {
  auto it = std::ranges::find_if(
      sessions_, [&session_id](const std::unique_ptr<XdgSession>& session) {
        return session->id() == session_id ||
               (session->restore_session() &&
                session->restore_session()->id() == session_id);
      });
  return it != sessions_.end() ? it->get() : nullptr;
}

void XdgSessionManager::DestroySession(XdgSession* session) {
  for (auto& existing : sessions_) {
    if (existing->restore_session() == session) {
      existing->ClearRestoreSession();
      return;
    }
  }
  auto [begin, end] = std::ranges::remove(sessions_, session,
                                          &std::unique_ptr<XdgSession>::get);
  sessions_.erase(begin, end);
}

std::unique_ptr<XdgSession> XdgSessionManager::GetSessionObject(
    const std::string& session_id,
    bool recover) {
  // Wait for the session on a private queue, so that events of unrelated
  // objects are left for the event loop to dispatch.
  wl_proxy* manager = manager_ ? reinterpret_cast<wl_proxy*>(manager_.get())
                               : reinterpret_cast<wl_proxy*>(xx_manager_.get());
  wl_event_queue* main_queue = wl_proxy_get_queue(manager);
  wl::Object<wl_event_queue> queue(
      wl_display_create_queue(connection_->display()));
  std::unique_ptr<XdgSession> session;
  wl_proxy* session_proxy = nullptr;
  {
    // The new session object inherits the queue of the wrapper.
    wl::Object<wl_proxy> wrapper(
        static_cast<wl_proxy*>(wl_proxy_create_wrapper(manager)));
    wl_proxy_set_queue(wrapper.get(), queue.get());
    const char* id = session_id.empty() ? nullptr : session_id.c_str();
    if (manager_) {
      auto* session_object = xdg_session_manager_v1_get_session(
          reinterpret_cast<xdg_session_manager_v1*>(wrapper.get()),
          recover ? XDG_SESSION_MANAGER_V1_REASON_RECOVER
                  : XDG_SESSION_MANAGER_V1_REASON_LAUNCH,
          id);
      session_proxy = reinterpret_cast<wl_proxy*>(session_object);
      session = std::make_unique<XdgSession>(session_object, this, session_id);
    } else {
      auto* session_object = xx_session_manager_v1_get_session(
          reinterpret_cast<xx_session_manager_v1*>(wrapper.get()),
          recover ? XX_SESSION_MANAGER_V1_REASON_RECOVER
                  : XX_SESSION_MANAGER_V1_REASON_LAUNCH,
          id);
      session_proxy = reinterpret_cast<wl_proxy*>(session_object);
      session = std::make_unique<XdgSession>(session_object, this, session_id);
    }
  }

  // TODO(crbug.com/352081012): Consider implementing a timeout mechanism.
  while (session->state() == XdgSession::State::kPending) {
    if (!connection_->RoundTripQueue(queue.get())) {
      break;
    }
  }

  // Move the session back to the main queue for later events, and dispatch
  // any of its events that were queued on the private queue in the meantime.
  wl_proxy_set_queue(session_proxy, main_queue);
  wl_display_dispatch_queue_pending(connection_->display(), queue.get());
  return session;
}

}  // namespace ui
