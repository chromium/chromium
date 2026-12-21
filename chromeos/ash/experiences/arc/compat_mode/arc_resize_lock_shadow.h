// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_EXPERIENCES_ARC_COMPAT_MODE_ARC_RESIZE_LOCK_SHADOW_H_
#define CHROMEOS_ASH_EXPERIENCES_ARC_COMPAT_MODE_ARC_RESIZE_LOCK_SHADOW_H_

#include <memory>
#include <optional>

#include "third_party/skia/include/core/SkColor.h"
#include "ui/decoration/decoration_source.h"

namespace gfx {
class Rect;
class RoundedCornersF;
}  // namespace gfx

namespace ui {
class Decoration;
}  // namespace ui

namespace arc {

// DecorationSource that draws the border (as a nine-patch texture) marking an
// ARC window as resize-locked.
class ArcResizeLockShadow : public ui::decoration::DecorationSource {
 public:
  DECLARE_SAFE_CAST_TARGET()

  static std::unique_ptr<ui::Decoration> Create(int corner_radius);

  ArcResizeLockShadow(int corner_radius, int thickness, SkColor color);
  ArcResizeLockShadow(const ArcResizeLockShadow&) = delete;
  ArcResizeLockShadow& operator=(const ArcResizeLockShadow&) = delete;
  ~ArcResizeLockShadow() override;

  int corner_radius() const { return corner_radius_; }
  int thickness() const { return thickness_; }
  SkColor color() const { return color_; }

  // ui::decoration::DecorationSource:
  std::optional<Details> GetDetails(
      const gfx::Rect& content_bounds,
      const gfx::RoundedCornersF& rounded_corners) override;

 private:
  const int corner_radius_;
  const int thickness_;
  const SkColor color_;
};

}  // namespace arc

#endif  // CHROMEOS_ASH_EXPERIENCES_ARC_COMPAT_MODE_ARC_RESIZE_LOCK_SHADOW_H_
