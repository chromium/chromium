// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_OVERSCROLL_OVERSCROLL_UTILS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_OVERSCROLL_OVERSCROLL_UTILS_H_

#include <optional>

#include "base/functional/function_ref.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "ui/gfx/geometry/point.h"

namespace blink {

class Element;
class LayoutBox;

// Shared helper utilities for overscroll containers and
// ::-internal-overscroll-area-parent pseudo-elements.
class CORE_EXPORT OverscrollUtils {
  STATIC_ONLY(OverscrollUtils);

 public:
  // Invokes |callback| for each content-moving (`push`) overscroll area parent
  // tracked by |container| in DOM order, stopping before |stop_before| if
  // provided.
  static void ForEachPushAreaParent(
      const Element& container,
      base::FunctionRef<void(const LayoutBox&)> callback,
      const Element* stop_before = nullptr);

  // Returns the scroll origin of the nearest preceding content-moving (`push`)
  // overscroll area parent for |box| (which may be either an overscroll
  // container or an ::-internal-overscroll-area-parent), or std::nullopt if
  // none precedes it.
  static std::optional<gfx::Point> FindPrecedingPushScrollOrigin(
      const LayoutBox& box);
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_OVERSCROLL_OVERSCROLL_UTILS_H_
