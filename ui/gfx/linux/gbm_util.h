// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_GFX_LINUX_GBM_UTIL_H_
#define UI_GFX_LINUX_GBM_UTIL_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "base/functional/function_ref.h"
#include "ui/gfx/buffer_types.h"
#include "ui/ozone/public/native_pixmap_usage.h"

namespace ui {

// Get GBM buffer object usage flags for a corresponding gfx::BufferUsage.
// Depending on the platform, certain usage flags may not be available (eg.
// GBM_BO_USE_HW_VIDEO_ENCODER on desktop linux).
uint32_t BufferUsageToGbmFlags(gfx::BufferUsage usage);

uint32_t NativePixmapUsageToGbmFlags(NativePixmapUsageSet usage);

// The modifier the driver picked when creating a buffer from a list of
// candidate modifiers, and whether that buffer could be imported back.
struct GbmModifierProbeResult {
  uint64_t modifier;
  bool imported;
};

// Calls `probe` with the remaining `modifiers` until it reports a buffer
// that could be imported, dropping the modifier picked by the driver (and
// passing it to `on_rejected`) after each failed import. Returns the
// remaining modifiers on success. Returns an empty vector if `probe` fails
// to create a buffer (returns nullopt), if every modifier is rejected, or if
// a rejected modifier is not in the list (e.g. DRM_FORMAT_MOD_INVALID from a
// driver without modifier support), since the driver would keep picking it.
std::vector<uint64_t> SelectGbmModifiers(
    std::vector<uint64_t> modifiers,
    base::FunctionRef<std::optional<GbmModifierProbeResult>(
        const std::vector<uint64_t>&)> probe,
    base::FunctionRef<void(uint64_t)> on_rejected);

}  // namespace ui

#endif  // UI_GFX_LINUX_GBM_UTIL_H_
