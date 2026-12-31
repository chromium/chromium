// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/xdg_activation.h"

#include <xdg-activation-v1-client-protocol.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/nix/xdg_util.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "ui/ozone/platform/wayland/common/wayland_object.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_seat.h"
#include "ui/ozone/platform/wayland/host/wayland_serial_tracker.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"

namespace ui {

namespace {
constexpr uint32_t kMaxVersion = 1;
}

// Wraps the actual activation token.
class XdgActivation::TokenRequest {
 public:
  TokenRequest(xdg_activation_v1* xdg_activation,
               WaylandConnection* connection,
               base::nix::XdgActivationTokenCallback callback);

  TokenRequest(const TokenRequest&) = delete;
  TokenRequest& operator=(const TokenRequest&) = delete;

  ~TokenRequest();

  void InitiateRequest();

  // Whether this request has been initiated with `window` as its requestor.
  bool IsFrom(const WaylandWindow* window) const {
    return requestor_ && requestor_.get() == window;
  }

  void AddClosureAfterDone(base::OnceClosure closure) {
    closures_after_done_.push_back(std::move(closure));
  }
  std::vector<base::OnceClosure> TakeClosuresAfterDone() {
    return std::move(closures_after_done_);
  }

 private:
  WaylandWindow* DetermineRequestor(
      const std::optional<wl::Serial>& serial) const;

  // xdg_activation_token_v1_listener callbacks:
  static void OnTokenReceived(void* data,
                              xdg_activation_token_v1* activation_token,
                              const char* token);

  void OnTimeout();
  void OnDone(std::string token);

  const raw_ptr<xdg_activation_v1> xdg_activation_;
  const raw_ptr<WaylandConnection> connection_;
  wl::Object<xdg_activation_token_v1> token_;
  // Callback to invoke when the server responds or timeout
  // occurs.
  base::nix::XdgActivationTokenCallback callback_;
  base::OneShotTimer timer_;
  // The window whose surface was set as the requestor surface.
  base::WeakPtr<WaylandWindow> requestor_;
  // Run by XdgActivation after `callback_` ran.
  std::vector<base::OnceClosure> closures_after_done_;
};

// static
constexpr char XdgActivation::kInterfaceName[];

// static
void XdgActivation::Instantiate(WaylandConnection* connection,
                                wl_registry* registry,
                                uint32_t name,
                                const std::string& interface,
                                uint32_t version) {
  CHECK_EQ(interface, kInterfaceName) << "Expected \"" << kInterfaceName
                                      << "\" but got \"" << interface << "\"";

  if (connection->xdg_activation_)
    return;

  auto instance = wl::Bind<::xdg_activation_v1>(registry, name,
                                                std::min(version, kMaxVersion));
  if (!instance) {
    LOG(ERROR) << "Failed to bind " << kInterfaceName;
    return;
  }
  connection->xdg_activation_ =
      std::make_unique<XdgActivation>(std::move(instance), connection);
}

XdgActivation::XdgActivation(wl::Object<xdg_activation_v1> xdg_activation_v1,
                             WaylandConnection* connection)
    : xdg_activation_v1_(std::move(xdg_activation_v1)),
      connection_(connection) {
  base::nix::SetXdgActivationTokenCreator(base::BindRepeating(
      &XdgActivation::RequestNewToken, base::Unretained(this)));
}

XdgActivation::~XdgActivation() {
  base::nix::SetXdgActivationTokenCreator({});
}

void XdgActivation::Activate(wl_surface* surface,
                             const std::string& token) const {
  xdg_activation_v1_activate(xdg_activation_v1_.get(), token.c_str(), surface);
}

bool XdgActivation::HasUserPressSerial() const {
  return connection_->serial_tracker()
      .GetSerial({wl::SerialType::kTouchPress, wl::SerialType::kMousePress,
                  wl::SerialType::kKeyPress})
      .has_value();
}

void XdgActivation::RequestNewToken(
    base::nix::XdgActivationTokenCallback callback) const {
  constexpr size_t kMaxQueueSize = 100;
  if (token_request_queue_.size() >= kMaxQueueSize) {
    LOG(WARNING) << "Max token request limit reached. "
                    "Will no longer enqueue requests.";
    std::move(callback).Run({});
    return;
  }
  token_request_queue_.push(std::make_unique<TokenRequest>(
      xdg_activation_v1_.get(), connection_,
      base::BindOnce(&XdgActivation::OnTokenRequestCompleted,
                     base::Unretained(const_cast<XdgActivation*>(this)),
                     std::move(callback))));
  // If the earlier activation request is still being served, store the
  // incoming request and try to initiate it after the current one is done.
  // Otherwise, initiate it immediately.
  if (token_request_queue_.size() == 1) {
    token_request_queue_.front()->InitiateRequest();
  }
}

void XdgActivation::OnTokenRequestCompleted(
    base::nix::XdgActivationTokenCallback callback,
    std::string token) {
  std::move(callback).Run(std::move(token));
  CHECK(!token_request_queue_.empty());
  auto closures = token_request_queue_.front()->TakeClosuresAfterDone();
  token_request_queue_.pop();
  if (!token_request_queue_.empty()) {
    token_request_queue_.front()->InitiateRequest();
  }
  for (auto& closure : closures) {
    std::move(closure).Run();
  }
}

bool XdgActivation::RunAfterTokenRequestFrom(const WaylandWindow* window,
                                             base::OnceClosure closure) const {
  // Only the front request has been sent to the server.
  if (token_request_queue_.empty() ||
      !token_request_queue_.front()->IsFrom(window)) {
    return false;
  }
  token_request_queue_.front()->AddClosureAfterDone(std::move(closure));
  return true;
}

XdgActivation::TokenRequest::TokenRequest(
    xdg_activation_v1* xdg_activation,
    WaylandConnection* connection,
    base::nix::XdgActivationTokenCallback callback)
    : xdg_activation_(xdg_activation),
      connection_(connection),
      callback_(std::move(callback)) {}

void XdgActivation::TokenRequest::InitiateRequest() {
  constexpr auto kMaxTokenRequestDelay = base::Milliseconds(500);
  timer_.Start(FROM_HERE, kMaxTokenRequestDelay,
               base::BindOnce(&XdgActivation::TokenRequest::OnTimeout,
                              base::Unretained(this)));
  auto* const token = xdg_activation_v1_get_activation_token(xdg_activation_);
  if (!token) {
    LOG(WARNING) << "Could not get an XDG activation token!";
    OnDone({});
    return;
  }
  token_ = wl::Object<xdg_activation_token_v1>(token);
  static constexpr xdg_activation_token_v1_listener kXdgActivationListener = {
      .done = &OnTokenReceived};
  xdg_activation_token_v1_add_listener(token_.get(), &kXdgActivationListener,
                                       this);

  // The most recent serial is used. Some compositors (e.g. KWin) require it to
  // be no older than the last user press. Others (e.g. Mutter) reject a pointer
  // serial once the pointer has left the surface, but accept the serial of a
  // newer wl_keyboard.enter, e.g. the one sent after a drag and drop session.
  // wl_pointer.enter serials are not used: Mutter never accepts them.
  auto serial = connection_->serial_tracker().GetSerial(
      {wl::SerialType::kTouchPress, wl::SerialType::kMousePress,
       wl::SerialType::kKeyPress, wl::SerialType::kKeyEnter});
  if (serial.has_value()) {
    xdg_activation_token_v1_set_serial(token_.get(), serial->value,
                                       connection_->seat()->wl_object());
  }
  if (auto* requestor = DetermineRequestor(serial)) {
    requestor_ = requestor->AsWeakPtr();
    xdg_activation_token_v1_set_surface(token_.get(),
                                        requestor->root_surface()->surface());
  }
  xdg_activation_token_v1_commit(token_.get());
}

WaylandWindow* XdgActivation::TokenRequest::DetermineRequestor(
    const std::optional<wl::Serial>& serial) const {
  WaylandWindow* window = nullptr;
  auto* const window_manager = connection_->window_manager();

  // The spec isn't clear about what types of surfaces should be used as
  // the requestor surface, but all implementations of xdg_activation_v1
  // known to date accept the currently keyboard focused surface for
  // activation. Update if needed once the upstream issue gets fixed:
  // https://gitlab.freedesktop.org/wayland/wayland-protocols/-/issues/129
  if (!serial.has_value()) {
    window = window_manager->GetCurrentActiveWindow();
  } else {
    switch (serial->type) {
      case wl::SerialType::kMouseEnter:
      case wl::SerialType::kMousePress:
        window = window_manager->GetCurrentPointerFocusedWindow();
        break;
      case wl::SerialType::kTouchPress:
        window = window_manager->GetCurrentTouchFocusedWindow();
        break;
      case wl::SerialType::kKeyPress:
      case wl::SerialType::kKeyEnter:
        window = window_manager->GetCurrentKeyboardFocusedWindow();
        break;
    }
  }
  // Compositors don't accept a subsurface (WaylandBubble) or an unmapped
  // surface as the requester; use the closest mapped xdg-role ancestor. A menu
  // popup is hidden before its command runs, but keeps pointer focus here until
  // the compositor sends wl_pointer.leave.
  while (window && (window->AsWaylandBubble() ||
                    (window->AsWaylandPopup() && !window->IsVisible()))) {
    window = window->GetXdgParentWindow();
  }
  return window;
}

void XdgActivation::TokenRequest::OnTimeout() {
  CHECK(!callback_.is_null(), base::NotFatalUntil::M163);
  DVLOG(1) << "token request timed out";
  // Run callback with an empty token if we did not receive a token from the
  // server yet.
  OnDone({});
}

void XdgActivation::TokenRequest::OnDone(std::string token) {
  // Cancel the timeout callback in case it hasn't timed out.
  timer_.Stop();
  // Move callback to local scope as the callback deletes this object.
  auto callback = std::move(callback_);
  std::move(callback).Run(std::move(token));
}

XdgActivation::TokenRequest::~TokenRequest() = default;

// static
void XdgActivation::TokenRequest::OnTokenReceived(
    void* data,
    xdg_activation_token_v1* activation_token,
    const char* token) {
  DVLOG(1) << "new token received from server: " << token;
  auto* const self = static_cast<XdgActivation::TokenRequest*>(data);
  CHECK(self);
  CHECK(!self->callback_.is_null(), base::NotFatalUntil::M163);
  CHECK(self->timer_.IsRunning(), base::NotFatalUntil::M163);
  self->OnDone(token);
}

}  // namespace ui
