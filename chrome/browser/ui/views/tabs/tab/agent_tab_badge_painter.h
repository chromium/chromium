// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_TAB_AGENT_TAB_BADGE_PAINTER_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_TAB_AGENT_TAB_BADGE_PAINTER_H_

// Shared painting utilities and geometry constants for the rounded-square
// per-tab agent indicator badge (radial glow background, centered 12x12
// content/icon rasterization, and optional corner status dot cutout). Limited
// to stateless badge rendering; view layout, animation, and state ownership
// live in the hosting tab views (e.g., AlertIndicatorButton).

#include "base/functional/function_ref.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/image/image_skia.h"

namespace gfx {
class Canvas;
}  // namespace gfx

namespace ui {
class ColorProvider;
class ImageModel;
}  // namespace ui

// Shared geometry for the rounded-square per-tab agent indicator badge and its
// optional corner status dot.
inline constexpr int kAgentTabBadgeContainerSize = 20;
inline constexpr float kAgentTabBadgeSize = 18.0f;
inline constexpr float kAgentTabBadgeCornerRadius = 5.5f;
inline constexpr int kAgentTabBadgeIconSize = 12;
inline constexpr float kAgentTabBadgeDotRadius = 2.5f;
inline constexpr float kAgentTabBadgeDotHaloRadius = 3.5f;

// Rasterizes `agent_icon` (or the fallback alert vector icon for `state` when
// empty) at `kAgentTabBadgeIconSize` x `kAgentTabBadgeIconSize`. Re-tints and
// sizes vector icons directly to avoid bitmap-downscaling placeholder icons.
// Returns a null ImageSkia if `color_provider` is null.
gfx::ImageSkia RasterizeAgentTabBadgeIcon(
    const ui::ImageModel& agent_icon,
    tabs::AgentIndicatorState state,
    const ui::ColorProvider* color_provider);

// Paints the soft-blue radial-glow rounded-square badge in `badge_rect`,
// invokes `paint_content` with the centered 12x12 content rect (clipped around
// any corner dot cutout halo), and paints the optional status dot on top.
// `canvas` must be non-null; if `color_provider` is null or `state` is `kNone`,
// this function is a no-op.
void PaintAgentTabBadgeWithContent(
    gfx::Canvas* canvas,
    const ui::ColorProvider* color_provider,
    const gfx::RectF& badge_rect,
    tabs::AgentIndicatorState state,
    bool mirror_dot_for_rtl,
    base::FunctionRef<void(gfx::Canvas*, const gfx::Rect&)> paint_content);

// Paints the soft-blue radial-glow rounded-square badge in `badge_rect` with
// `icon_12x12` (if non-null) centered inside and an optional corner status dot
// for `state`. `canvas` must be non-null; if `color_provider` is null or
// `state` is `kNone`, this function is a no-op.
void PaintAgentTabBadge(gfx::Canvas* canvas,
                        const ui::ColorProvider* color_provider,
                        const gfx::RectF& badge_rect,
                        const gfx::ImageSkia& icon_12x12,
                        tabs::AgentIndicatorState state,
                        bool mirror_dot_for_rtl = false);

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_TAB_AGENT_TAB_BADGE_PAINTER_H_
