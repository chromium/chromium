// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_IDLE_IDLE_INTERNAL_H_
#define UI_BASE_IDLE_IDLE_INTERNAL_H_

#include <optional>

#include "base/component_export.h"
#include "base/memory/scoped_refptr.h"
#include "build/build_config.h"
#include "build/config/linux/dbus/buildflags.h"
#include "ui/base/idle/idle.h"

#if BUILDFLAG(IS_LINUX) && BUILDFLAG(USE_DBUS)
namespace dbus {
class Bus;
}  // namespace dbus
#endif

namespace ui {

// An optional idle state set by tests via a ScopedSetIdleState to override the
// actual idle state of the system.
COMPONENT_EXPORT(UI_BASE_IDLE) std::optional<IdleState>& IdleStateForTesting();

#if BUILDFLAG(IS_LINUX) && BUILDFLAG(USE_DBUS)
// Overrides the D-Bus bus used by the Linux screen saver watcher and resets any
// existing watcher instance. Passing nullptr clears the override and resets
// the instance.
COMPONENT_EXPORT(UI_BASE_IDLE)
void SetScreenSaverWatcherBusForTesting(scoped_refptr<dbus::Bus> bus);
#endif

}  // namespace ui

#endif  // UI_BASE_IDLE_IDLE_INTERNAL_H_
