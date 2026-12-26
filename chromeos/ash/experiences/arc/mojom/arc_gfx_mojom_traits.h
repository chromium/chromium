// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_EXPERIENCES_ARC_MOJOM_ARC_GFX_MOJOM_TRAITS_H_
#define CHROMEOS_ASH_EXPERIENCES_ARC_MOJOM_ARC_GFX_MOJOM_TRAITS_H_

#include "base/check_op.h"
#include "chromeos/ash/experiences/arc/mojom/gfx.mojom-shared.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/range/range.h"

namespace mojo {

template <>
struct StructTraits<arc::mojom::RectDataView, gfx::Rect> {
  static int32_t left(const gfx::Rect& r) { return r.x(); }
  static int32_t top(const gfx::Rect& r) { return r.y(); }
  static int32_t right(const gfx::Rect& r) { return r.right(); }
  static int32_t bottom(const gfx::Rect& r) { return r.bottom(); }

  static bool Read(arc::mojom::RectDataView data, gfx::Rect* out);
};

template <>
struct StructTraits<arc::mojom::RangeDataView, gfx::Range> {
  static uint32_t start(const gfx::Range& r) { return r.start(); }
  static uint32_t end(const gfx::Range& r) { return r.end(); }

  static bool Read(arc::mojom::RangeDataView data, gfx::Range* out);
};

template <>
struct StructTraits<arc::mojom::SizeDataView, gfx::Size> {
  static int width(const gfx::Size& r) {
    DCHECK_GE(r.width(), 0);
    return r.width();
  }

  static int height(const gfx::Size& r) {
    DCHECK_GE(r.height(), 0);
    return r.height();
  }

  static bool Read(arc::mojom::SizeDataView data, gfx::Size* out);
};

}  // namespace mojo

#endif  // CHROMEOS_ASH_EXPERIENCES_ARC_MOJOM_ARC_GFX_MOJOM_TRAITS_H_
