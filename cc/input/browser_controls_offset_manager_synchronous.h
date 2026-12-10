// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CC_INPUT_BROWSER_CONTROLS_OFFSET_MANAGER_SYNCHRONOUS_H_
#define CC_INPUT_BROWSER_CONTROLS_OFFSET_MANAGER_SYNCHRONOUS_H_

#include <optional>
#include <utility>
#include <vector>

#include "base/time/time.h"
#include "cc/cc_export.h"
#include "cc/input/browser_controls_offset_manager_interface.h"
#include "cc/input/browser_controls_state.h"
#include "components/viz/common/quads/offset_tag.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace cc {

class BrowserControlsOffsetManagerClient;
struct BrowserControlsAnimationParams;

// Browser-controls offset manager for the synchronous compositor (Android
// WebView). The embedder owns the controls position and sends the visible
// height directly with each draw via `SetTopControlsVisibleHeight()`. This
// manager never consumes scrolls, runs animations, or reports snap hints.
class CC_EXPORT BrowserControlsOffsetManagerSynchronous
    : public BrowserControlsOffsetManagerInterface {
 public:
  // `client` must be non-null and must outlive this manager.
  explicit BrowserControlsOffsetManagerSynchronous(
      BrowserControlsOffsetManagerClient* client);
  BrowserControlsOffsetManagerSynchronous(
      const BrowserControlsOffsetManagerSynchronous&) = delete;
  BrowserControlsOffsetManagerSynchronous& operator=(
      const BrowserControlsOffsetManagerSynchronous&) = delete;
  ~BrowserControlsOffsetManagerSynchronous() override;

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
  // Top content offset placed by the previous `SetTopControlsVisibleHeight()`
  // draw, or `std::nullopt` until the first draw with active top controls.
  // Reset when `TopControlsHeight() <= 0`, and lowered to a shorter
  // `TopControlsHeight()` that arrives while the page is at its bottom.
  std::optional<float> last_content_top_offset_;
};

}  // namespace cc

#endif  // CC_INPUT_BROWSER_CONTROLS_OFFSET_MANAGER_SYNCHRONOUS_H_
