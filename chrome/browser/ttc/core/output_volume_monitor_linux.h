// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_OUTPUT_VOLUME_MONITOR_LINUX_H_
#define CHROME_BROWSER_TTC_CORE_OUTPUT_VOLUME_MONITOR_LINUX_H_

#include <pulse/pulseaudio.h>

#include <memory>

#include "chrome/browser/ttc/core/output_volume_monitor.h"

namespace ttc {

// Function-pointer table for the libpulse.so.0 calls used by the Linux
// OutputVolumeMonitor so unit tests can inject a fake implementation.
struct PulseApi {
  pa_threaded_mainloop* (*threaded_mainloop_new)() = nullptr;
  void (*threaded_mainloop_free)(pa_threaded_mainloop*) = nullptr;
  int (*threaded_mainloop_start)(pa_threaded_mainloop*) = nullptr;
  void (*threaded_mainloop_stop)(pa_threaded_mainloop*) = nullptr;
  void (*threaded_mainloop_lock)(pa_threaded_mainloop*) = nullptr;
  void (*threaded_mainloop_unlock)(pa_threaded_mainloop*) = nullptr;
  pa_mainloop_api* (*threaded_mainloop_get_api)(pa_threaded_mainloop*) =
      nullptr;

  pa_context* (*context_new)(pa_mainloop_api*, const char*) = nullptr;
  void (*context_unref)(pa_context*) = nullptr;
  int (*context_connect)(pa_context*,
                         const char*,
                         pa_context_flags_t,
                         const pa_spawn_api*) = nullptr;
  void (*context_disconnect)(pa_context*) = nullptr;
  pa_context_state_t (*context_get_state)(const pa_context*) = nullptr;
  void (*context_set_state_callback)(pa_context*,
                                     pa_context_notify_cb_t,
                                     void*) = nullptr;
  void (*context_set_subscribe_callback)(pa_context*,
                                         pa_context_subscribe_cb_t,
                                         void*) = nullptr;
  pa_operation* (*context_subscribe)(pa_context*,
                                     pa_subscription_mask_t,
                                     pa_context_success_cb_t,
                                     void*) = nullptr;
  pa_operation* (*context_get_sink_info_by_name)(pa_context*,
                                                 const char*,
                                                 pa_sink_info_cb_t,
                                                 void*) = nullptr;
  void (*operation_unref)(pa_operation*) = nullptr;
};

// Creates a Linux OutputVolumeMonitor backed by `pulse_api` instead of loading
// libpulse.so.0.
std::unique_ptr<OutputVolumeMonitor> CreateOutputVolumeMonitorLinuxForTesting(
    OutputVolumeMonitor::StateChangedCallback callback,
    PulseApi pulse_api);

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_OUTPUT_VOLUME_MONITOR_LINUX_H_
