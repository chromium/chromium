// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/input/browser_controls_offset_manager_synchronous.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/notreached.h"
#include "base/time/time.h"
#include "cc/input/browser_controls_offset_manager_client.h"
#include "cc/input/browser_controls_state.h"
#include "components/viz/common/quads/offset_tag.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace cc {

namespace {

// The viewport counts as scrolled to its bottom within this distance of its
// maximum scroll offset, as in
// `Viewport::ShouldBrowserControlsConsumeScroll()`.
constexpr float kEpsilon = 0.1f;

}  // namespace

BrowserControlsOffsetManagerSynchronous::
    BrowserControlsOffsetManagerSynchronous(
        BrowserControlsOffsetManagerClient* client)
    : BrowserControlsOffsetManagerInterface(client) {}

BrowserControlsOffsetManagerSynchronous::
    ~BrowserControlsOffsetManagerSynchronous() = default;

std::vector<viz::OffsetTagValue>
BrowserControlsOffsetManagerSynchronous::GetOffsetTagValues() const {
  return {};
}

std::pair<float, float>
BrowserControlsOffsetManagerSynchronous::TopControlsShownRatioRange() {
  return std::make_pair(0.0f, 1.0f);
}

std::pair<float, float>
BrowserControlsOffsetManagerSynchronous::BottomControlsShownRatioRange() {
  return std::make_pair(0.0f, 1.0f);
}

bool BrowserControlsOffsetManagerSynchronous::HasAnimation() {
  return false;
}

void BrowserControlsOffsetManagerSynchronous::OnBrowserControlsParamsChanged(
    bool animate_changes) {
  const float controls_height = TopControlsHeight();
  if (controls_height <= 0) {
    last_content_top_offset_.reset();
    return;
  }
  if (last_content_top_offset_.has_value()) {
    // Controls that got shorter than they were last drawn take the content up
    // with them, and the next draw counter-scrolls for that as for any other
    // move. At the bottom of the page the viewport that grew with the shorter
    // controls has moved the page already, so there the drawn offset follows
    // the controls instead. That is exact for a page that was at its bottom. A
    // page that the resize only brought to its bottom ends up higher than it
    // was, by the distance that it had from the bottom.
    //
    // The viewport has its size for the new params by now. Whether that left
    // the page at its bottom has to be read before the ratio below changes the
    // viewport once more.
    const bool page_moved_with_controls =
        *last_content_top_offset_ > controls_height &&
        client().HaveRootScrollNode() &&
        client().ViewportScrollOffset().y() + kEpsilon >=
            client().MaxViewportScrollOffsetY();
    const auto [min_ratio, max_ratio] = TopControlsShownRatioRange();
    client().SetCurrentBrowserControlsShownRatio(
        std::clamp(*last_content_top_offset_ / controls_height, min_ratio,
                   max_ratio),
        BottomControlsShownRatio());
    if (page_moved_with_controls) {
      last_content_top_offset_ = controls_height;
    }
  }
}

void BrowserControlsOffsetManagerSynchronous::SetAnimation(
    const BrowserControlsAnimationParams& params) {
  NOTREACHED() << "Only valid when the browser drives controls animations";
}

gfx::Vector2dF
BrowserControlsOffsetManagerSynchronous::SetTopControlsVisibleHeight(
    int visible_height) {
  const float controls_height = TopControlsHeight();
  if (controls_height <= 0) {
    // No top controls are active yet. The embedder sends the current visible
    // height on every draw, so the redraw after VisualProperties arrives will
    // apply it once `controls_height > 0`.
    return gfx::Vector2dF();
  }

  const auto [min_ratio, max_ratio] = TopControlsShownRatioRange();
  // The bottom controls stay where they are.
  client().SetCurrentBrowserControlsShownRatio(
      std::clamp(static_cast<float>(visible_height) / controls_height,
                 min_ratio, max_ratio),
      BottomControlsShownRatio());

  const float new_content_top_offset = ContentTopOffset();
  const std::optional<float> old_content_top_offset =
      std::exchange(last_content_top_offset_, new_content_top_offset);
  // Before the first draw with top controls, `ContentTopOffset()` only reflects
  // the default initial shown ratio rather than a previously drawn position.
  // Skip counter-scrolling on this first update so a page that loads already
  // scrolled (for example at a fragment) does not jump.
  if (!old_content_top_offset.has_value()) {
    return gfx::Vector2dF();
  }
  return gfx::Vector2dF(0.0f, new_content_top_offset - *old_content_top_offset);
}

void BrowserControlsOffsetManagerSynchronous::ScrollBegin() {}

gfx::Vector2dF BrowserControlsOffsetManagerSynchronous::ScrollBy(
    const gfx::Vector2dF& pending_delta,
    bool is_inertial) {
  return pending_delta;
}

void BrowserControlsOffsetManagerSynchronous::ScrollEnd(
    const gfx::Vector2dF& compensated_scroll_delta) {}

void BrowserControlsOffsetManagerSynchronous::PinchBegin() {}

void BrowserControlsOffsetManagerSynchronous::PinchEnd() {}

gfx::Vector2dF BrowserControlsOffsetManagerSynchronous::Animate(
    base::TimeTicks monotonic_time) {
  NOTREACHED() << "Synchronous browser controls never animate";
}

void BrowserControlsOffsetManagerSynchronous::ResetAnimations() {}

void BrowserControlsOffsetManagerSynchronous::OnBrowserControlsStateUpdated(
    BrowserControlsState constraints,
    BrowserControlsState current,
    bool animate) {}

}  // namespace cc
