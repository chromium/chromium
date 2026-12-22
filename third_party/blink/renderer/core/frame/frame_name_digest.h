// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_FRAME_NAME_DIGEST_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_FRAME_NAME_DIGEST_H_

#include <optional>

#include "third_party/blink/public/common/frame/frame_name_digest.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

// Returns the digest of a frame name, or nullopt if `name` is empty.
CORE_EXPORT std::optional<FrameNameDigest> ComputeFrameNameDigest(
    const String& name);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_FRAME_NAME_DIGEST_H_
