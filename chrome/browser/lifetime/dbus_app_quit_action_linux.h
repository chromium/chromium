// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LIFETIME_DBUS_APP_QUIT_ACTION_LINUX_H_
#define CHROME_BROWSER_LIFETIME_DBUS_APP_QUIT_ACTION_LINUX_H_

#include <string>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"

namespace dbus {
class Bus;
}  // namespace dbus

// GNOME Shell's "Quit" (in the dash or app grid) activates "app.quit" through
// the org.gtk.Actions interface whose unique bus name and object path a window
// advertises. Without it, the shell sends a close request to each window, and
// session restore then treats every window except the last one as closed by
// the user. Kill switch for exporting the action.
BASE_DECLARE_FEATURE(kDbusAppQuitAction);

inline constexpr char kDbusAppQuitActionObjectPath[] =
    "/org/chromium/Application";

// Runs with the unique name of the bus that the action is exported on, or with
// an empty string if `kDbusAppQuitAction` is disabled or exporting failed.
using DbusAppQuitActionExportedCallback =
    base::OnceCallback<void(const std::string& unique_bus_name)>;

// Exports org.gtk.Actions with a single parameterless "quit" action at
// `kDbusAppQuitActionObjectPath` once, and runs `on_exported` (if non-null)
// when done, or right away if the action is already exported. Activating the
// action runs `quit_callback` after replying. `bus` (default: the shared
// session bus) and `quit_callback` (default: chrome::AttemptUserExit()) are
// only used by the first call; tests pass their own.
void ExportDbusAppQuitAction(DbusAppQuitActionExportedCallback on_exported = {},
                             scoped_refptr<dbus::Bus> bus = nullptr,
                             base::RepeatingClosure quit_callback = {});

// Forgets the export so that the next ExportDbusAppQuitAction() call exports
// again.
void ResetDbusAppQuitActionForTesting();

#endif  // CHROME_BROWSER_LIFETIME_DBUS_APP_QUIT_ACTION_LINUX_H_
