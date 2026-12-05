// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INPUT_MONITOR_LOCAL_HOTKEY_INPUT_MONITOR_MAC_H_
#define REMOTING_HOST_INPUT_MONITOR_LOCAL_HOTKEY_INPUT_MONITOR_MAC_H_

#include <CoreGraphics/CGEventTypes.h>

namespace remoting {

// Returns true if `event` is a key-down of the local disconnect shortcut,
// Control+Option+Escape. Both Control and Option must be held, and Shift and
// Command must not be. Events injected by this CRD host process (the remote
// user's input) are ignored, while hardware events (pid 0) and events posted by
// other local software (such as assistive tools) are accepted.
bool IsLocalDisconnectHotkeyEvent(CGEventType type, CGEventRef event);

}  // namespace remoting

#endif  // REMOTING_HOST_INPUT_MONITOR_LOCAL_HOTKEY_INPUT_MONITOR_MAC_H_
