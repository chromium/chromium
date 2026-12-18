// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_GPU_VIDEO_ENCODE_ACCELERATOR_FACTORY_H_
#define MEDIA_GPU_VIDEO_ENCODE_ACCELERATOR_FACTORY_H_

#include <memory>
#include <optional>

#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "media/gpu/media_gpu_export.h"
#include "media/video/video_encode_accelerator.h"

namespace gpu {
class Scheduler;
}  // namespace gpu

namespace media {

// Interface for a factory of one hardware VideoEncodeAccelerator backend.
//
// A factory is the single source of truth for the capabilities of its backend:
// it determines the supported profiles without instantiating an encoder, and
// hands them to every encoder it creates.
class MEDIA_GPU_EXPORT VideoEncodeAcceleratorFactory {
 public:
  VideoEncodeAcceleratorFactory(const VideoEncodeAcceleratorFactory&) = delete;
  VideoEncodeAcceleratorFactory& operator=(
      const VideoEncodeAcceleratorFactory&) = delete;

  virtual ~VideoEncodeAcceleratorFactory();

  // Returns the profiles supported by the encoders created by this factory.
  // The first successful probe result (including an empty list) is cached,
  // since querying the platform may be costly. If ComputeSupportedProfiles()
  // returns std::nullopt (indicating a transient failure or a backend that is
  // not yet ready, e.g. V4L2 devices appearing after GPU process startup),
  // returns an empty list without caching so future calls can retry.
  // Thread-safe.
  VideoEncodeAccelerator::SupportedProfiles GetSupportedProfiles() const;

  // Creates a VideoEncodeAccelerator, or returns nullptr if the backend is not
  // available. `gpu_scheduler` may be null when the caller does not have one
  // (e.g. in tests or for backends that do not use it).
  // Thread-safe.
  std::unique_ptr<VideoEncodeAccelerator> CreateVEA(
      gpu::Scheduler* gpu_scheduler) const;

 protected:
  VideoEncodeAcceleratorFactory();

  // Queries the platform for the supported profiles. Returning std::nullopt
  // indicates a transient failure or not-yet-ready backend and causes
  // GetSupportedProfiles() to retry on subsequent calls; any engaged value
  // (including an empty vector) is cached definitively.
  //
  // Called by GetSupportedProfiles() without holding the cache lock until a
  // result is cached, so implementations must be thread-safe and safe to call
  // concurrently with both itself and CreateVEAInternal().
  virtual std::optional<VideoEncodeAccelerator::SupportedProfiles>
  ComputeSupportedProfiles() const = 0;

  // Creates a VideoEncodeAccelerator, or returns nullptr if the backend is not
  // available. Called by CreateVEA(). Implementations must be thread-safe and
  // safe to call concurrently with both itself and ComputeSupportedProfiles().
  virtual std::unique_ptr<VideoEncodeAccelerator> CreateVEAInternal(
      gpu::Scheduler* gpu_scheduler) const = 0;

 private:
  mutable base::Lock lock_;
  mutable std::optional<VideoEncodeAccelerator::SupportedProfiles>
      supported_profiles_ GUARDED_BY(lock_);
};

}  // namespace media

#endif  // MEDIA_GPU_VIDEO_ENCODE_ACCELERATOR_FACTORY_H_
