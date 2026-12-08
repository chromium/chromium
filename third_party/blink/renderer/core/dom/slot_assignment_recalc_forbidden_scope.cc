// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_forbidden_scope.h"

#include "base/check_op.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

namespace blink {

unsigned SlotAssignmentRecalcForbiddenScope::depth_ = 0;

SlotAssignmentRecalcForbiddenScope::SlotAssignmentRecalcForbiddenScope() {
  DCHECK(IsMainThread());
  ++depth_;
  CHECK_NE(depth_, 0u);
}

SlotAssignmentRecalcForbiddenScope::~SlotAssignmentRecalcForbiddenScope() {
  DCHECK(IsMainThread());
  CHECK_NE(depth_, 0u);
  --depth_;
}

SlotAssignmentRecalcForbiddenScope::AllowForSVGImage::AllowForSVGImage(
    base::PassKey<SVGImage>,
    const Document& document) {
  DCHECK(IsMainThread());
  if (!document.InStyleRecalc()) {
    reset_depth_.emplace(&SlotAssignmentRecalcForbiddenScope::depth_, 0u);
  }
}

SlotAssignmentRecalcForbiddenScope::AllowForSVGImage::~AllowForSVGImage() {
  DCHECK(IsMainThread());
  CHECK(!reset_depth_.has_value() || depth_ == 0u);
}

}  // namespace blink
