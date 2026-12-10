// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/context_lost_exit_handler.h"

#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_preferences.h"

namespace gpu {

bool ShouldAlwaysExitOnContextLost(const GpuPreferences& gpu_preferences) {
  // Exit on context lost always by default on all platforms. Remove
  // kAlwaysExitOnContextLost after M160 ships on stable.
  return base::FeatureList::IsEnabled(features::kAlwaysExitOnContextLost) ||
         gpu_preferences.use_passthrough_cmd_decoder ||
         gpu_preferences.gr_context_type != GrContextType::kGL;
}

// static
ContextLostExitHandler& ContextLostExitHandler::GetInstance() {
  static base::NoDestructor<ContextLostExitHandler> instance;
  return *instance.get();
}

ContextLostExitHandler::ContextLostExitHandler() = default;

void ContextLostExitHandler::SetExitCallback(ExitCallback callback) {
  base::AutoLock auto_lock(lock_);
  // Don't allow overwriting a non-null callback except to clear it.
  CHECK(callback.is_null() || exit_callback_.is_null());
  exit_callback_ = std::move(callback);
}

void ContextLostExitHandler::MaybeExit(std::string_view reason) {
  ExitCallback callback;
  {
    base::AutoLock auto_lock(lock_);
    if (!exit_callback_) {
      return;
    }
    callback = exit_callback_;
  }
  callback.Run(reason);
}

}  // namespace gpu
