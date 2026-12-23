/*
 * Copyright (C) 2010 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Computer, Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_AUDIO_HRTF_ELEVATION_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_AUDIO_HRTF_ELEVATION_H_

#include <memory>

#include "base/memory/stack_allocated.h"
#include "third_party/blink/renderer/platform/audio/hrtf_kernel.h"
#include "third_party/blink/renderer/platform/platform_export.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace blink {

class AudioBus;

// HRTFElevation contains all of the HRTFKernels (one left ear and one right ear
// per azimuth angle) for a particular elevation.

class PLATFORM_EXPORT HRTFElevation final {
  USING_FAST_MALLOC(HRTFElevation);

 public:
  // Loads and returns an HRTFElevation with the given HRTF database subject
  // id and elevation from browser (or WebKit.framework) resources.
  // Normally, there will only be a single HRTF database set, but this API
  // supports the possibility of multiple ones with different names.
  // Interpolated azimuths will be generated based on InterpolationFactor.
  // Valid values for elevation are -45 -> +90 in 15 degree increments.
  static std::unique_ptr<HRTFElevation>
  CreateForSubject(int subject_resource_id, int elevation, float sample_rate);

  static void SetAudioBusForTesting(scoped_refptr<AudioBus> bus);

  // Given two HRTFElevations, and an interpolation factor x: 0 -> 1, returns an
  // interpolated HRTFElevation.
  static std::unique_ptr<HRTFElevation> CreateByInterpolatingSlices(
      HRTFElevation* hrtf_elevation1,
      HRTFElevation* hrtf_elevation2,
      float x);

  HRTFElevation(const HRTFElevation&) = delete;
  HRTFElevation& operator=(const HRTFElevation&) = delete;

  // Total number of azimuths after interpolation.
  static unsigned NumberOfAzimuths();

  struct HRTFKernels {
    STACK_ALLOCATED();

   public:
    HRTFKernel* kernel_l = nullptr;
    HRTFKernel* kernel_r = nullptr;
    double frame_delay_l = 0.0;
    double frame_delay_r = 0.0;
  };

  // Returns the left and right kernels for the given azimuth index, along with
  // the interpolated left and right frame delays based on `azimuth_blend`
  // (0 -> 1).
  HRTFKernels GetKernelsFromAzimuth(double azimuth_blend,
                                    unsigned azimuth_index) const;

 private:
  HRTFElevation(std::unique_ptr<HRTFKernelList> kernel_list_l,
                std::unique_ptr<HRTFKernelList> kernel_list_r,
                int elevation)
      : kernel_list_l_(std::move(kernel_list_l)),
        kernel_list_r_(std::move(kernel_list_r)),
        elevation_angle_(elevation) {}

  // Returns the list of left or right ear HRTFKernels for all the azimuths
  // going from 0 to 360 degrees.
  HRTFKernelList* KernelListL() { return kernel_list_l_.get(); }
  HRTFKernelList* KernelListR() { return kernel_list_r_.get(); }

  std::unique_ptr<HRTFKernelList> kernel_list_l_;
  std::unique_ptr<HRTFKernelList> kernel_list_r_;
  const double elevation_angle_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_AUDIO_HRTF_ELEVATION_H_
