// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_COMMAND_BUFFER_SERVICE_CONTEXT_LOST_EXIT_HANDLER_H_
#define GPU_COMMAND_BUFFER_SERVICE_CONTEXT_LOST_EXIT_HANDLER_H_

#include <string_view>

#include "base/functional/callback.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "gpu/command_buffer/service/gpu_command_buffer_service_export.h"

namespace gpu {

struct GpuPreferences;

// Returns true if GPU context loss should always exit the GPU process for the
// given configuration.
GPU_COMMAND_BUFFER_SERVICE_EXPORT bool ShouldAlwaysExitOnContextLost(
    const GpuPreferences& gpu_preferences);

// Process-wide singleton tracking whether context loss should immediately
// terminate the GPU process. All functions are thread safe.
class GPU_COMMAND_BUFFER_SERVICE_EXPORT ContextLostExitHandler {
 public:
  using ExitCallback = base::RepeatingCallback<void(std::string_view reason)>;

  static ContextLostExitHandler& GetInstance();

  ContextLostExitHandler(const ContextLostExitHandler&) = delete;
  ContextLostExitHandler& operator=(const ContextLostExitHandler&) = delete;
  ~ContextLostExitHandler() = delete;

  // Sets the callback invoked to terminate the GPU process on context loss.
  // Pass a null callback to disable immediate exit.
  void SetExitCallback(ExitCallback callback);

  // If an exit callback is registered it will invoke it and exit the process.
  void MaybeExit(std::string_view reason);

 private:
  friend class base::NoDestructor<ContextLostExitHandler>;

  ContextLostExitHandler();

  base::Lock lock_;
  ExitCallback exit_callback_ GUARDED_BY(lock_);
};

}  // namespace gpu

#endif  // GPU_COMMAND_BUFFER_SERVICE_CONTEXT_LOST_EXIT_HANDLER_H_
