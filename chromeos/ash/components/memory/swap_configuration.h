// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_MEMORY_SWAP_CONFIGURATION_H_
#define CHROMEOS_ASH_COMPONENTS_MEMORY_SWAP_CONFIGURATION_H_

#include "base/component_export.h"

namespace ash {

// Configures memory pressure thresholds in resourced based on whether ARC is
// enabled. This method should be called after the user logs in, since that is
// the earliest time when we know if ARC is enabled or not. It can be called
// additional times if `arc_enabled` changes during a session.
COMPONENT_EXPORT(ASH_MEMORY) void ConfigureSwap(bool arc_enabled);

}  // namespace ash

#endif  // CHROMEOS_ASH_COMPONENTS_MEMORY_SWAP_CONFIGURATION_H_
