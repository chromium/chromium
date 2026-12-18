// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/video_encode_accelerator_factory.h"

#include <utility>

namespace media {

VideoEncodeAcceleratorFactory::VideoEncodeAcceleratorFactory() = default;

VideoEncodeAcceleratorFactory::~VideoEncodeAcceleratorFactory() = default;

VideoEncodeAccelerator::SupportedProfiles
VideoEncodeAcceleratorFactory::GetSupportedProfiles() const {
  {
    base::AutoLock auto_lock(lock_);
    if (supported_profiles_) {
      return *supported_profiles_;
    }
  }

  std::optional<VideoEncodeAccelerator::SupportedProfiles> profiles =
      ComputeSupportedProfiles();
  if (!profiles) {
    return {};
  }

  base::AutoLock auto_lock(lock_);
  if (!supported_profiles_) {
    supported_profiles_ = std::move(*profiles);
  }
  return *supported_profiles_;
}

std::unique_ptr<VideoEncodeAccelerator>
VideoEncodeAcceleratorFactory::CreateVEA(gpu::Scheduler* gpu_scheduler) const {
  return CreateVEAInternal(gpu_scheduler);
}

}  // namespace media
