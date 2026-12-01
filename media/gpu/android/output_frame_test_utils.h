// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_GPU_ANDROID_OUTPUT_FRAME_TEST_UTILS_H_
#define MEDIA_GPU_ANDROID_OUTPUT_FRAME_TEST_UTILS_H_

#include <android/hardware_buffer.h>
#include <stdint.h>

#include "base/android/scoped_hardware_buffer_handle.h"
#include "ui/gfx/geometry/size.h"

namespace media::output_frame_test_utils {

// Minimum usage that passes CodecWrapper validation; leaving out
// COMPOSER_OVERLAY lets allocation succeed on more devices.
inline constexpr uint64_t kDefaultTestAhbUsage =
    AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;

// Allocates an R8G8B8A8_UNORM AHB. Returns an invalid handle if allocation
// fails; the test then calls GTEST_SKIP().
base::android::ScopedHardwareBufferHandle CreateTestAhb(
    const gfx::Size& size,
    uint64_t usage = kDefaultTestAhbUsage);

}  // namespace media::output_frame_test_utils

#endif  // MEDIA_GPU_ANDROID_OUTPUT_FRAME_TEST_UTILS_H_
