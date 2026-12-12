// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_AGENT_ACTIVITY_SHADER_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_AGENT_ACTIVITY_SHADER_H_

#include "chrome/browser/ui/tabs/tab_enums.h"
#include "third_party/skia/include/core/SkM44.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"

namespace cc {
class PaintShader;
}  // namespace cc

// Geometry and mode parameters for painting an agent activity effect around or
// inside a unified tab pill.
struct TabAgentActivityPaintParams {
  // Values match `u_mode` in `kTabAgentActivitySkSL`.
  enum class RenderMode {
    kOuterGlow = 0,
    kInnerRim = 1,
  };

  gfx::RectF paint_bounds;
  gfx::RectF shape_rect;
  gfx::RoundedCornersF shape_radii;
  RenderMode mode = RenderMode::kOuterGlow;
  bool fade_left_edge = false;
  bool fade_right_edge = false;
};

// Resolved theme color stops (unpremultiplied sRGB in [0, 1]) passed as SkSL
// uniforms for the tab agent activity effect.
struct TabAgentActivityPalette {
  SkV4 accent{0.659f, 0.780f, 0.980f, 1.0f};
  SkV4 comp{0.718f, 0.818f, 0.984f, 1.0f};
  SkV4 end{0.788f, 0.863f, 0.988f, 1.0f};
  SkV4 rim{0.511f, 0.675f, 0.941f, 1.0f};
  bool is_dark = false;
};

// Builds an SkSL `cc::PaintShader` for the given agent activity state and
// geometry, sharing a single compiled runtime effect seed across tabs. Returns
// nullptr when `state` is `kNone` or either rect is empty.
sk_sp<cc::PaintShader> BuildTabAgentActivityShader(
    tabs::AgentActivityState state,
    const TabAgentActivityPaintParams& params,
    const TabAgentActivityPalette& palette,
    float time_seconds,
    float opacity,
    bool static_pose,
    float pixel_scale);

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_AGENT_ACTIVITY_SHADER_H_
