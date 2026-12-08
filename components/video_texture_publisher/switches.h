// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VIDEO_TEXTURE_PUBLISHER_SWITCHES_H_
#define COMPONENTS_VIDEO_TEXTURE_PUBLISHER_SWITCHES_H_

#include "base/feature_list.h"

namespace video_texture_publisher::features {

// Kill-switch for `--video-texture-share-name` GPU video texture publishing per
// docs/flag_guarding_guidelines.md. Enabled by default because publishing
// remains inert unless `--video-texture-share-name` is explicitly passed.
// TODO(crbug.com/428022619): Remove 1-2 milestones after launch.
BASE_DECLARE_FEATURE(kVideoTexturePublisher);

}  // namespace video_texture_publisher::features

namespace video_texture_publisher::switches {

// Target frame rate (in frames per second) for Syphon/Spout GPU video texture
// sharing. Defaults to 60.
inline constexpr char kVideoTextureShareFps[] = "video-texture-share-fps";

// Enables zero-copy GPU video texture sharing (Spout2 on Windows, Syphon /
// IOSurface on macOS, NativePixmap DMA-BUF on Linux) and specifies the
// sender/server channel name visible to local receivers.
inline constexpr char kVideoTextureShareName[] = "video-texture-share-name";

}  // namespace video_texture_publisher::switches

#endif  // COMPONENTS_VIDEO_TEXTURE_PUBLISHER_SWITCHES_H_
