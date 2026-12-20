// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DBUS_XDG_INHIBIT_SESSION_MONITOR_H_
#define COMPONENTS_DBUS_XDG_INHIBIT_SESSION_MONITOR_H_

#include <cstdint>
#include <memory>
#include <string>

#include "base/component_export.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "components/dbus/utils/connect_to_signal.h"
#include "dbus/object_path.h"

namespace dbus {
class Bus;
class ObjectProxy;
}  // namespace dbus

namespace dbus_xdg {

class Session;

// Watches the desktop session state through a session state monitor of
// org.freedesktop.portal.Inhibit (version 2 or later for screensaver state,
// version 3 or later for session end), which works inside Flatpak and Snap
// sandboxes and on desktops without other notifications (e.g. KDE Plasma).
// https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.Inhibit.html
//
// When the session state becomes "Query End", the monitor acknowledges it with
// QueryEndResponse() right away, since the portal waits at most one second for
// the acknowledgement. The session may still return to "Running" (e.g. when
// the user cancels logout because another application inhibits it), so
// `session_ending_callback` runs only once the state becomes "Ending".
class COMPONENT_EXPORT(COMPONENTS_DBUS) InhibitSessionMonitor {
 public:
  // Session states reported in the "session-state" member of StateChanged.
  // The values are defined by the org.freedesktop.portal.Inhibit spec.
  enum class SessionState : uint32_t {
    kRunning = 1,
    kQueryEnd = 2,
    kEnding = 3,
  };

  // The minimum version of the Inhibit interface that supports CreateMonitor
  // and reports "screensaver-active" in StateChanged.
  static constexpr uint32_t kMinMonitorVersion = 2;

  // The minimum version of the Inhibit interface that reports
  // "session-state" and supports QueryEndResponse().
  static constexpr uint32_t kMinSessionStateVersion = 3;

  // Both constructors start monitoring on `bus`, which must be a non-null
  // session bus. All callbacks must be non-null. None of the callbacks run
  // after `this` is destroyed.

  // Monitors session end. `session_ending_callback` runs at most once when the
  // session state becomes "Ending" (requires Inhibit portal version 3 or
  // later).
  InhibitSessionMonitor(scoped_refptr<dbus::Bus> bus,
                        base::OnceClosure session_ending_callback);

  // Monitors the screensaver state. `screensaver_active_callback` runs whenever
  // StateChanged reports "screensaver-active" (requires Inhibit portal version
  // 2 or later). `failed_callback` runs
  // asynchronously if monitoring cannot be started (portal unavailable,
  // interface version too old, signal connection failure, or CreateMonitor
  // failure).
  InhibitSessionMonitor(
      scoped_refptr<dbus::Bus> bus,
      base::RepeatingCallback<void(bool)> screensaver_active_callback,
      base::OnceClosure failed_callback);
  InhibitSessionMonitor(const InhibitSessionMonitor&) = delete;
  InhibitSessionMonitor& operator=(const InhibitSessionMonitor&) = delete;
  ~InhibitSessionMonitor();

  // Whether the monitor session has been created, for testing.
  bool has_session_for_testing() const;

 private:
  InhibitSessionMonitor(
      scoped_refptr<dbus::Bus> bus,
      base::OnceClosure session_ending_callback,
      base::RepeatingCallback<void(bool)> screensaver_active_callback,
      base::OnceClosure failed_callback);

  void OnPortalReady(uint32_t version);
  void OnStateChangedConnected(const std::string& interface_name,
                               const std::string& signal_name,
                               bool success);
  void OnSessionCreated(Session* session);
  void OnStateChanged(dbus_utils::ConnectToSignalResultSig<"oa{sv}"> result);
  void NotifyFailed();
  void RunFailedCallback(base::OnceClosure callback);

  const scoped_refptr<dbus::Bus> bus_;
  raw_ptr<dbus::ObjectProxy> portal_proxy_ = nullptr;
  uint32_t portal_version_ = 0;
  base::OnceClosure session_ending_callback_;
  base::RepeatingCallback<void(bool)> screensaver_active_callback_;
  base::OnceClosure failed_callback_;

  // The object path of the monitor session. Known before CreateMonitor
  // returns, so StateChanged signals sent before the Request::Response signal
  // are not missed.
  dbus::ObjectPath session_path_;
  std::unique_ptr<Session> session_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<InhibitSessionMonitor> weak_ptr_factory_{this};
};

}  // namespace dbus_xdg

#endif  // COMPONENTS_DBUS_XDG_INHIBIT_SESSION_MONITOR_H_
