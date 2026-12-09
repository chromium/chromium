// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "chrome/browser/ttc/core/output_volume_monitor.h"

namespace ttc {

// static
std::unique_ptr<OutputVolumeMonitor> OutputVolumeMonitor::CreateForPlatform(
    StateChangedCallback callback) {
  return nullptr;
}

}  // namespace ttc
