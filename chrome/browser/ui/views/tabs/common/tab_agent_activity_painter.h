// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_AGENT_ACTIVITY_PAINTER_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_AGENT_ACTIVITY_PAINTER_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/views/tabs/common/tab_agent_activity_shader.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "content/public/browser/gpu_data_manager_observer.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/compositor_animation_observer.h"
#include "ui/views/view_observer.h"

class TabStyleViews;

namespace content {
class GpuDataManager;
}  // namespace content

namespace gfx {
class Canvas;
}  // namespace gfx

namespace ui {
class ColorProvider;
}  // namespace ui

namespace views {
class View;
}  // namespace views

// Renders the animated agent activity effect for a unified TabView directly
// into its paint pass without allocating a separate ui::Layer (preserving
// TabCollectionZOrderManager back-to-front ordering).
class TabAgentActivityPainter : public ui::CompositorAnimationObserver,
                                public content::GpuDataManagerObserver,
                                public views::ViewObserver {
 public:
  // `host_view` must be non-null and outlive `this`. `on_fade_out_complete`, if
  // non-null, runs when a fade-out to `kNone` finishes.
  explicit TabAgentActivityPainter(
      views::View* host_view,
      base::RepeatingClosure on_fade_out_complete = base::RepeatingClosure());
  TabAgentActivityPainter(const TabAgentActivityPainter&) = delete;
  TabAgentActivityPainter& operator=(const TabAgentActivityPainter&) = delete;
  ~TabAgentActivityPainter() override;

  // Transitions the effect to `state`, animating opacity unless reduced motion
  // is enabled or the host is not visible.
  void SetState(tabs::AgentActivityState state);

  // Resets the effect to `kNone` immediately without invoking
  // `on_fade_out_complete_`.
  void StopImmediately();

  // Paints the current effect into `canvas` (`canvas` must be non-null).
  void Paint(gfx::Canvas* canvas,
             const TabAgentActivityPaintParams& params) const;

  // Returns true while an agent activity state is visible or fading out.
  bool IsShowing() const;
  tabs::AgentActivityState target_state() const { return target_state_; }
  float opacity() const { return opacity_; }

  // Resolves shader color stops from `color_provider`, returning the default
  // palette when `color_provider` is null or lacks header colors.
  static TabAgentActivityPalette ResolvePalette(
      const ui::ColorProvider* color_provider);

  // Computes shader geometry and render mode for a tab styled by `tab_styling`
  // in `orientation`.
  static TabAgentActivityPaintParams BuildPaintParams(
      const TabStyleViews& tab_styling,
      TabStripOrientation orientation);

  // ui::CompositorAnimationObserver:
  void OnAnimationStep(base::TimeTicks timestamp) override;
  void OnCompositingShuttingDown(ui::Compositor* compositor) override;

  // content::GpuDataManagerObserver:
  void OnGpuInfoUpdate() override;

  // views::ViewObserver:
  void OnViewAddedToWidget(views::View* observed_view) override;
  void OnViewRemovedFromWidget(views::View* observed_view) override;
  void OnViewVisibilityChanged(views::View* observed_view,
                               views::View* starting_view,
                               bool visible) override;
  void OnViewThemeChanged(views::View* observed_view) override;
  void OnViewIsDeleting(views::View* observed_view) override;

  void SetHardwareAccelerationForTesting(bool enabled);

 private:
  bool IsHostVisible() const;
  bool NeedsAnimation(bool host_visible) const;
  // Reconciles compositor observation and pending fade-outs with visibility,
  // reduced-motion, and GPU state.
  void SyncAnimationState();
  void SyncAnimationStateForVisibility(bool host_visible);
  void SnapOpacity(float opacity);
  // Clears state after a fade-out completes and optionally runs
  // `on_fade_out_complete_`.
  void FinalizeFadeOut(bool notify);
  void StartObservingCompositor();
  void StopObservingCompositor();
  // Paints a static software-blurred fallback when GPU rasterization or SkSL
  // shader creation is unavailable (`canvas` must be non-null).
  void PaintFallback(gfx::Canvas* canvas,
                     const TabAgentActivityPaintParams& params) const;

  const raw_ref<views::View> host_view_;
  base::RepeatingClosure on_fade_out_complete_;

  tabs::AgentActivityState target_state_ = tabs::AgentActivityState::kNone;
  tabs::AgentActivityState rendered_state_ = tabs::AgentActivityState::kNone;
  float opacity_ = 0.0f;
  float fade_start_opacity_ = 0.0f;
  base::TimeTicks fade_start_time_;
  base::TimeTicks animation_start_time_;
  float elapsed_seconds_ = 0.0f;

  TabAgentActivityPalette palette_;
  bool has_hardware_acceleration_ = true;

  base::ScopedObservation<ui::Compositor, ui::CompositorAnimationObserver>
      compositor_observation_{this};
  base::ScopedObservation<content::GpuDataManager,
                          content::GpuDataManagerObserver>
      gpu_data_manager_observation_{this};
  base::ScopedObservation<views::View, views::ViewObserver>
      host_view_observation_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_AGENT_ACTIVITY_PAINTER_H_
