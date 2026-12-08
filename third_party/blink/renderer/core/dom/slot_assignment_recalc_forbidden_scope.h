// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_DOM_SLOT_ASSIGNMENT_RECALC_FORBIDDEN_SCOPE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_DOM_SLOT_ASSIGNMENT_RECALC_FORBIDDEN_SCOPE_H_

#include <optional>

#include "base/auto_reset.h"
#include "base/types/pass_key.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace blink {

class Document;
class SVGImage;

// Marks a region where the tree is unstable (in the middle of a DOM mutation,
// during layout-tree detach, or during style, layout, compositing inputs,
// pre-paint, paint, or post-layout/post-lifecycle observation walks), so slot
// assignment recalc must not run in any document (rule R5 in
// slot_assignment.h). The counter is global rather than per-document so that
// cross-document traversals cannot bypass the guard. This is enforced in
// release builds by SlotAssignment::RecalcShadowRoots().
class CORE_EXPORT [[nodiscard]] SlotAssignmentRecalcForbiddenScope {
  STACK_ALLOCATED();

 public:
  SlotAssignmentRecalcForbiddenScope();
  SlotAssignmentRecalcForbiddenScope(
      const SlotAssignmentRecalcForbiddenScope&) = delete;
  SlotAssignmentRecalcForbiddenScope& operator=(
      const SlotAssignmentRecalcForbiddenScope&) = delete;
  ~SlotAssignmentRecalcForbiddenScope();

  static bool IsForbidden() { return depth_ > 0; }

  // SVGImage owns an isolated, scriptless Page whose lifecycle update can run
  // while an outer Page is in layout or paint. That isolated document cannot
  // share DOM nodes with the outer Page, so it may flush its own slot
  // assignments (provided it is not already in style recalc) before
  // re-entering SlotAssignmentRecalcForbiddenScope for its own
  // style/layout/paint.
  class CORE_EXPORT [[nodiscard]] AllowForSVGImage {
    STACK_ALLOCATED();

   public:
    AllowForSVGImage(base::PassKey<SVGImage>, const Document&);
    AllowForSVGImage(const AllowForSVGImage&) = delete;
    AllowForSVGImage& operator=(const AllowForSVGImage&) = delete;
    ~AllowForSVGImage();

   private:
    std::optional<base::AutoReset<unsigned>> reset_depth_;
  };

 private:
  // TODO(crbug.com/589824264): Consider whether a process-global counter is
  // overly restrictive and could be scoped to the local frame root instead
  // (taking care for cross-page/popup references and frameless documents).
  static unsigned depth_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_DOM_SLOT_ASSIGNMENT_RECALC_FORBIDDEN_SCOPE_H_
