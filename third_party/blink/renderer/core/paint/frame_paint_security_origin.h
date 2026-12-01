// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_FRAME_PAINT_SECURITY_ORIGIN_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_FRAME_PAINT_SECURITY_ORIGIN_H_

#include "third_party/blink/renderer/core/core_export.h"

namespace blink {

class LocalFrame;
struct PaintFrameSecurityOrigin;

// Returns true if `frame` has a local parent frame with the same HTML origin
// (ignoring `document.domain` and `universal_access_`) and the same non-empty
// agent cluster ID (ignoring `cross_agent_cluster_access_`).
CORE_EXPORT bool CanPaintSubframeForReadBack(const LocalFrame& frame);

// Computes the `PaintFrameSecurityOrigin` for `frame` by walking up local
// parent frames while `CanPaintSubframeForReadBack` holds to find the root of
// `frame`'s same-origin frame transitive closure. Returns nullptr if
// `ReadBackDisallowedMitigation` is disabled.
CORE_EXPORT const PaintFrameSecurityOrigin* PaintFrameSecurityOriginForFrame(
    const LocalFrame& frame);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_PAINT_FRAME_PAINT_SECURITY_ORIGIN_H_
