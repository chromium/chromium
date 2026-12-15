// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metal_util/device.h"

#import <Metal/Metal.h>

#include "base/logging.h"
#include "build/build_config.h"

namespace metal {

id<MTLDevice> GetDefaultDevice() {
#if BUILDFLAG(IS_MAC) && defined(ARCH_CPU_X86_64)
  // First attempt to find a low power device to use. Apple Silicon Macs have a
  // single unified GPU, and MTLDevice.lowPower is deprecated on Apple Silicon.
  for (id<MTLDevice> device in MTLCopyAllDevices()) {
    if (device.lowPower) {
      return device;
    }
  }
#endif
  // Failing that, use the system default device.
  id<MTLDevice> system_default = MTLCreateSystemDefaultDevice();
  if (!system_default) {
    DLOG(ERROR) << "Failed to find MTLDevice.";
    return nil;
  }

  return system_default;
}

}  // namespace metal
