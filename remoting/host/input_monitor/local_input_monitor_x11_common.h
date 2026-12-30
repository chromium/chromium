// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INPUT_MONITOR_LOCAL_INPUT_MONITOR_X11_COMMON_H_
#define REMOTING_HOST_INPUT_MONITOR_LOCAL_INPUT_MONITOR_X11_COMMON_H_

#include "base/auto_reset.h"
#include "base/containers/flat_set.h"
#include "ui/events/devices/x11/xinput_util.h"
#include "ui/gfx/x/connection.h"
#include "ui/gfx/x/xinput.h"

namespace remoting {

// Returns the input event mask used by all the X11 local input monitors.
// Since the mask is set for the root window, each input monitor must use
// the same mask. Includes XI2 raw touch events when `xinput_version` is
// XInput 2.2 or newer.
x11::Input::XIEventMask CommonXIEventMaskForRootWindow(
    x11::Connection::ExtensionVersion xinput_version);

// Queries XInput2 and returns the set of DeviceIds corresponding to synthetic
// XTEST devices ("XTEST keyboard" and "XTEST pointer").
base::flat_set<x11::Input::DeviceId> GetXTestDeviceIds(
    x11::Connection* connection);

// Returns true if the X Input extension, which the X11 local input monitors
// need, is available. Logs an error if it is not. `connection` must not be
// null.
bool IsXInputAvailable(x11::Connection* connection);

// Makes `IsXInputAvailable()` return false while the returned `base::AutoReset`
// is alive.
base::AutoReset<bool> ForceXInputUnavailableForTesting();

}  // namespace remoting

#endif  // REMOTING_HOST_INPUT_MONITOR_LOCAL_INPUT_MONITOR_X11_COMMON_H_
