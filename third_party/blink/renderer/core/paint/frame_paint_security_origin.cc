// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/frame_paint_security_origin.h"

#include "base/check.h"
#include "base/memory/scoped_refptr.h"
#include "base/unguessable_token.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_frame_security_origin.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"

namespace blink {

bool CanPaintSubframeForReadBack(const LocalFrame& frame) {
  const auto* parent = DynamicTo<LocalFrame>(frame.Tree().Parent());
  if (!parent) {
    return false;
  }
  const SecurityContext* security_context = frame.GetSecurityContext();
  CHECK(security_context);
  const SecurityOrigin* origin = security_context->GetSecurityOrigin();
  CHECK(origin);
  const SecurityContext* parent_context = parent->GetSecurityContext();
  CHECK(parent_context);
  const SecurityOrigin* parent_origin = parent_context->GetSecurityOrigin();
  CHECK(parent_origin);
  return origin->IsSameOriginWith(parent_origin) &&
         !origin->AgentClusterId().is_empty() &&
         origin->AgentClusterId() == parent_origin->AgentClusterId();
}

const PaintFrameSecurityOrigin* PaintFrameSecurityOriginForFrame(
    const LocalFrame& frame) {
  if (!RuntimeEnabledFeatures::ReadBackDisallowedMitigationEnabled()) {
    return nullptr;
  }
  const LocalFrame* same_origin_root = &frame;
  while (const auto* parent =
             DynamicTo<LocalFrame>(same_origin_root->Tree().Parent())) {
    if (!CanPaintSubframeForReadBack(*same_origin_root)) {
      break;
    }
    same_origin_root = parent;
  }
  const SecurityContext* security_context =
      same_origin_root->GetSecurityContext();
  CHECK(security_context);
  const SecurityOrigin* origin = security_context->GetSecurityOrigin();
  CHECK(origin);
  return MakeGarbageCollected<PaintFrameSecurityOrigin>(
      scoped_refptr<const SecurityOrigin>(origin),
      same_origin_root->GetLocalFrameToken());
}

}  // namespace blink
