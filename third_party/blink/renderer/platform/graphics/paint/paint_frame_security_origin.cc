// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/paint/paint_frame_security_origin.h"

#include <utility>

#include "base/check.h"
#include "base/memory/values_equivalent.h"
#include "base/unguessable_token.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

// static
bool PaintFrameSecurityOrigin::CanReadBack(
    const PaintFrameSecurityOrigin* reader_origin,
    const PaintFrameSecurityOrigin* content_origin) {
  return reader_origin && base::ValuesEquivalent(reader_origin, content_origin);
}

PaintFrameSecurityOrigin::PaintFrameSecurityOrigin(
    scoped_refptr<const SecurityOrigin> same_origin_root_security_origin,
    const LocalFrameToken& same_origin_root_frame_token)
    : same_origin_root_security_origin_(
          std::move(same_origin_root_security_origin)),
      same_origin_root_frame_token_(same_origin_root_frame_token) {
  CHECK(same_origin_root_security_origin_);
}

PaintFrameSecurityOrigin::~PaintFrameSecurityOrigin() = default;

bool PaintFrameSecurityOrigin::operator==(
    const PaintFrameSecurityOrigin& other) const {
  return same_origin_root_frame_token_ == other.same_origin_root_frame_token_ &&
         same_origin_root_security_origin_->IsSameOriginWith(
             other.same_origin_root_security_origin_.get()) &&
         same_origin_root_security_origin_->AgentClusterId() ==
             other.same_origin_root_security_origin_->AgentClusterId();
}

String PaintFrameSecurityOrigin::ToString() const {
  return Format("{} (root={})",
                same_origin_root_security_origin_->ToRawString(),
                same_origin_root_frame_token_.ToString());
}

}  // namespace blink
