// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_OUTPUT_VOLUME_MONITOR_MAC_H_
#define CHROME_BROWSER_TTC_CORE_OUTPUT_VOLUME_MONITOR_MAC_H_

#include <CoreAudio/CoreAudio.h>
#include <dispatch/dispatch.h>

#include <cstdint>
#include <memory>

#include "base/containers/span.h"
#include "chrome/browser/ttc/core/output_volume_monitor.h"

namespace ttc {

// Thin wrapper around CoreAudio HAL calls used by the macOS
// OutputVolumeMonitor so unit tests can inject a fake implementation.
class CoreAudioClient {
 public:
  virtual ~CoreAudioClient() = default;

  virtual bool HasProperty(AudioObjectID object_id,
                           const AudioObjectPropertyAddress& address) = 0;
  virtual OSStatus GetPropertyData(AudioObjectID object_id,
                                   const AudioObjectPropertyAddress& address,
                                   base::span<uint8_t> data) = 0;
  virtual OSStatus AddPropertyListenerBlock(
      AudioObjectID object_id,
      const AudioObjectPropertyAddress& address,
      dispatch_queue_t queue,
      AudioObjectPropertyListenerBlock block) = 0;
  virtual OSStatus RemovePropertyListenerBlock(
      AudioObjectID object_id,
      const AudioObjectPropertyAddress& address,
      dispatch_queue_t queue,
      AudioObjectPropertyListenerBlock block) = 0;
};

// Creates a macOS OutputVolumeMonitor backed by `client` instead of the system
// CoreAudio HAL.
std::unique_ptr<OutputVolumeMonitor> CreateOutputVolumeMonitorMacForTesting(
    OutputVolumeMonitor::StateChangedCallback callback,
    std::unique_ptr<CoreAudioClient> client);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_OUTPUT_VOLUME_MONITOR_MAC_H_
