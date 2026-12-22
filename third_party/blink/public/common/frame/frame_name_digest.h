// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_FRAME_FRAME_NAME_DIGEST_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_FRAME_FRAME_NAME_DIGEST_H_

#include <array>
#include <cstdint>

namespace blink {

// A collision resistant digest of a frame name, used to compare names without
// sending them.
using FrameNameDigest = std::array<uint8_t, 32>;

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_FRAME_FRAME_NAME_DIGEST_H_
