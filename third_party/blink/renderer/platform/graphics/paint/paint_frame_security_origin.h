// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_PAINT_PAINT_FRAME_SECURITY_ORIGIN_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_PAINT_PAINT_FRAME_SECURITY_ORIGIN_H_

#include "base/memory/scoped_refptr.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/platform_export.h"
#include "third_party/blink/renderer/platform/wtf/forward.h"

namespace blink {

class SecurityOrigin;

// Identifies the same-origin frame transitive closure that produced a
// PaintChunk or owns a canvas drawable (`EffectPaintPropertyNode::
// CanvasDrawableState`).
//
// Normally, html-in-canvas (`drawElementImage`) skips non-same-origin frames
// during paint via `PaintFlag::kReadBackAllowedRendering`. As defense-in-depth
// against cross-origin frame content being painted anyway, paint chunks are
// checked against the owning canvas's `PaintFrameSecurityOrigin` before being
// included in canvas drawable recordings.
//
// A same-origin frame transitive closure is a maximal connected set of local
// frames where each child frame has a local parent with the same HTML origin
// (`SecurityOrigin::IsSameOriginWith`, ignoring `document.domain` and
// `universal_access_`) and the same non-empty agent cluster ID
// (`SecurityOrigin::AgentClusterId`, ignoring `cross_agent_cluster_access_`).
// Walking up `LocalFrame` parents while that relation holds reaches
// `same_origin_root`. Recording both `same_origin_root`'s `SecurityOrigin`
// (checked via `IsSameOriginWith` and `AgentClusterId`) and `LocalFrameToken`
// is sufficient to:
//   1. Isolate same-origin frames separated by a cross-origin ancestor (e.g.,
//      `A1 -> B -> A2`): `A1`'s root token is `A1`, whereas `A2` stops at `B`
//      so its root token is `A2`.
//   2. Allow subframes to draw their own same-origin transitive closures (e.g.,
//      `A -> B1 -> B2`): both `B1` and `B2` resolve to root `(origin(B), B1)`.
struct PLATFORM_EXPORT PaintFrameSecurityOrigin final
    : public GarbageCollected<PaintFrameSecurityOrigin> {
  // Returns true iff both origins are non-null and belong to the same
  // transitive closure of same-origin frames. Fails closed if either is null.
  static bool CanReadBack(const PaintFrameSecurityOrigin* reader_origin,
                          const PaintFrameSecurityOrigin* content_origin);

  PaintFrameSecurityOrigin(
      scoped_refptr<const SecurityOrigin> same_origin_root_security_origin,
      const LocalFrameToken& same_origin_root_frame_token);
  ~PaintFrameSecurityOrigin();

  bool operator==(const PaintFrameSecurityOrigin& other) const;
  String ToString() const;

  void Trace(Visitor*) const {}

 private:
  scoped_refptr<const SecurityOrigin> same_origin_root_security_origin_;
  LocalFrameToken same_origin_root_frame_token_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_GRAPHICS_PAINT_PAINT_FRAME_SECURITY_ORIGIN_H_
