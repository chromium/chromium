// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INPUT_MONITOR_LOCAL_MOUSE_INPUT_MONITOR_MAC_H_
#define REMOTING_HOST_INPUT_MONITOR_LOCAL_MOUSE_INPUT_MONITOR_MAC_H_

#include "base/auto_reset.h"

namespace remoting {

// Forces event-tap creation to fail in `LocalMouseInputMonitorMac` while the
// returned `base::AutoReset` is alive.
base::AutoReset<bool> ForceMouseEventTapCreationFailureForTesting();

}  // namespace remoting

#endif  // REMOTING_HOST_INPUT_MONITOR_LOCAL_MOUSE_INPUT_MONITOR_MAC_H_
