// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/android/output_frame_test_utils.h"

#include "base/numerics/safe_conversions.h"

namespace media::output_frame_test_utils {

base::android::ScopedHardwareBufferHandle CreateTestAhb(const gfx::Size& size,
                                                        uint64_t usage) {
  if (size.IsEmpty()) {
    return base::android::ScopedHardwareBufferHandle();
  }
  AHardwareBuffer_Desc desc = {};
  desc.width = base::checked_cast<uint32_t>(size.width());
  desc.height = base::checked_cast<uint32_t>(size.height());
  desc.layers = 1;
  desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
  desc.usage = usage;
  AHardwareBuffer* buffer = nullptr;
  if (AHardwareBuffer_allocate(&desc, &buffer) != 0 || !buffer) {
    return base::android::ScopedHardwareBufferHandle();
  }
  return base::android::ScopedHardwareBufferHandle::Adopt(buffer);
}

}  // namespace media::output_frame_test_utils
