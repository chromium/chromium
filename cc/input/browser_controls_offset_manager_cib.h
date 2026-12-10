// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CC_INPUT_BROWSER_CONTROLS_OFFSET_MANAGER_CIB_H_
#define CC_INPUT_BROWSER_CONTROLS_OFFSET_MANAGER_CIB_H_

#include <optional>
#include <utility>
#include <vector>

#include "base/time/time.h"
#include "cc/cc_export.h"
#include "cc/input/browser_controls_animation.h"
#include "cc/input/browser_controls_offset_manager_interface.h"
#include "cc/input/browser_controls_snap_animation_controller.h"
#include "cc/input/browser_controls_snap_hint.h"
#include "cc/input/browser_controls_state.h"
#include "components/viz/common/quads/offset_tag.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace cc {

class BrowserControlsOffsetManagerClient;
struct BrowserControlsAnimationParams;

// Browser-controls offset manager for Controls-in-Browser (CIB). Runs in the
// renderer compositor, and in its Viz display tree when TreesInViz is enabled;
// never in the browser process. The browser process owns the controls
// position; this class only applies the positions and animations that the
// browser process sends, and reports snap animation hints derived from
// scrolling so that the browser process can decide when to animate.
class CC_EXPORT BrowserControlsOffsetManagerCib
    : public BrowserControlsOffsetManagerInterface {
 public:
  explicit BrowserControlsOffsetManagerCib(
      BrowserControlsOffsetManagerClient* client);
  BrowserControlsOffsetManagerCib(const BrowserControlsOffsetManagerCib&) =
      delete;
  BrowserControlsOffsetManagerCib& operator=(
      const BrowserControlsOffsetManagerCib&) = delete;
  ~BrowserControlsOffsetManagerCib() override;

  // BrowserControlsOffsetManagerInterface:
  std::vector<viz::OffsetTagValue> GetOffsetTagValues() const override;
  std::pair<float, float> TopControlsShownRatioRange() override;
  std::pair<float, float> BottomControlsShownRatioRange() override;
  bool HasAnimation() override;
  void OnBrowserControlsParamsChanged(bool animate_changes) override;
  void SetAnimation(const BrowserControlsAnimationParams& params) override;
  gfx::Vector2dF SetTopControlsVisibleHeight(int visible_height) override;
  void ScrollBegin() override;
  gfx::Vector2dF ScrollBy(const gfx::Vector2dF& pending_delta,
                          bool is_inertial) override;
  void ScrollEnd(const gfx::Vector2dF& compensated_scroll_delta) override;
  void PinchBegin() override;
  void PinchEnd() override;
  gfx::Vector2dF Animate(base::TimeTicks monotonic_time) override;
  void ResetAnimations() override;

 protected:
  // BrowserControlsOffsetManagerInterface:
  void OnBrowserControlsStateUpdated(BrowserControlsState constraints,
                                     BrowserControlsState current,
                                     bool animate) override;

 private:
  // Reports `hint` to the browser process unless it repeats the last hint
  // of the current scroll sequence.
  void ReportSnapHint(std::optional<BrowserControlsSnapHint> hint);

  // Sets the shown ratios, allowing ratios above 1 for visible heights above
  // the heights of the controls.
  void SetShownRatios(float top_ratio, float bottom_ratio);

  // Animations of the visible heights of the controls, in physical pixels,
  // driven by the browser process. The shown ratios follow the visible heights
  // at the current heights of the controls, so that the visible heights are
  // right even if the heights change during the animation, e.g. when the new
  // heights for a browser controls height change arrive after the animation
  // started.
  BrowserControlsAnimation top_controls_animation_;
  BrowserControlsAnimation bottom_controls_animation_;

  // The visible heights of the controls, in physical pixels. This is either
  // the current height while animations are running, or the latest height value
  // the controls animated to in the previous animation. These values stay until
  // the next animation, so that they are applied if the heights change after
  // the animation starts.
  std::optional<float> top_visible_height_;
  std::optional<float> bottom_visible_height_;

  // The maximum shown ratios. Above 1 while a visible height is above the
  // height of the control, e.g. when a control shrinks before the animation
  // brings it to its new height.
  float top_max_shown_ratio_ = 1.0f;
  float bottom_max_shown_ratio_ = 1.0f;

  BrowserControlsSnapAnimationController snap_controller_;
  // The last hint reported during the current scroll sequence.
  std::optional<BrowserControlsSnapHint> last_reported_hint_;
  bool pinch_gesture_active_ = false;
};

}  // namespace cc

#endif  // CC_INPUT_BROWSER_CONTROLS_OFFSET_MANAGER_CIB_H_
