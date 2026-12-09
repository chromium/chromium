// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_OUTPUT_VOLUME_MONITOR_WIN_H_
#define CHROME_BROWSER_TTC_CORE_OUTPUT_VOLUME_MONITOR_WIN_H_

#include <mmdeviceapi.h>

#include <wrl/client.h>

#include <memory>

#include "chrome/browser/ttc/core/output_volume_monitor.h"

namespace ttc {

// Creates a Windows OutputVolumeMonitor backed by `enumerator` instead of
// CoCreateInstance(MMDeviceEnumerator).
std::unique_ptr<OutputVolumeMonitor> CreateOutputVolumeMonitorWinForTesting(
    OutputVolumeMonitor::StateChangedCallback callback,
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_OUTPUT_VOLUME_MONITOR_WIN_H_
