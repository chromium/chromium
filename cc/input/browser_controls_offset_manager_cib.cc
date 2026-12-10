// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/input/browser_controls_offset_manager_cib.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "cc/input/browser_controls_animation.h"
#include "cc/input/browser_controls_animation_params.h"
#include "cc/input/browser_controls_offset_manager_client.h"
#include "cc/input/browser_controls_state.h"
#include "components/viz/common/quads/offset_tag.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace cc {

namespace {

constexpr int64_t kAnimationMaxDurationMs = 200;

// Returns the shown ratio for `visible_height` with a control of
// `controls_height`. A control without height keeps `current_ratio`, since its
// shown ratio doesn't affect layout and can't represent a visible height.
float ShownRatio(float visible_height,
                 float controls_height,
                 float current_ratio) {
  return controls_height > 0.0f ? visible_height / controls_height
                                : current_ratio;
}

// Schedules `animation` of the visible height of a control from
// `start_visible_height` to `target_visible_height` over `duration` using
// `curve` so the shown-ratio update and viewport counter-scroll occur in the
// same impl frame.
void StartAnimation(BrowserControlsAnimation& animation,
                    float start_visible_height,
                    float target_visible_height,
                    base::TimeDelta duration,
                    const BrowserControlsAnimation::Curve& curve) {
  if (start_visible_height == target_visible_height) {
    return;
  }
  // Passing the target for both start and stop resolves in one frame at zero
  // duration because `Tick()` evaluates the start value at `start_time_` and
  // `IsComplete()` finishes immediately.
  const float start_value =
      duration.is_zero() ? target_visible_height : start_visible_height;
  animation.Initialize(
      start_visible_height < target_visible_height
          ? BrowserControlsAnimation::Direction::kShowingControls
          : BrowserControlsAnimation::Direction::kHidingControls,
      start_value, target_visible_height, duration,
      /*jump_to_end_on_reset=*/false, curve);
}

}  // namespace

BrowserControlsOffsetManagerCib::BrowserControlsOffsetManagerCib(
    BrowserControlsOffsetManagerClient* client)
    : BrowserControlsOffsetManagerInterface(client),
      snap_controller_(client, kAnimationMaxDurationMs) {}

BrowserControlsOffsetManagerCib::~BrowserControlsOffsetManagerCib() = default;

std::vector<viz::OffsetTagValue>
BrowserControlsOffsetManagerCib::GetOffsetTagValues() const {
  // TODO(crbug.com/524720687): Remove content_offset_tag once
  // kControlsInBrowser is enabled by default and renderer input and hit
  // testing no longer assume web content starts at the origin.
  if (TopControlsHeight() <= 0) {
    return {};
  }
  const viz::OffsetTag& content_offset_tag =
      GetOffsetTagModifications().tags.content_offset_tag;
  if (!content_offset_tag) {
    return {};
  }
  // ViewAndroid::OnTopControlsChanged() also rounds the offset before handing
  // it off to Android.
  const float offset = TopControlsHeight() - ContentTopOffset();
  return {{.tag = content_offset_tag,
           .offset = gfx::Vector2dF(0.0f, -std::round(offset))}};
}

std::pair<float, float>
BrowserControlsOffsetManagerCib::TopControlsShownRatioRange() {
  return std::make_pair(0.0f, top_max_shown_ratio_);
}

std::pair<float, float>
BrowserControlsOffsetManagerCib::BottomControlsShownRatioRange() {
  return std::make_pair(0.0f, bottom_max_shown_ratio_);
}

bool BrowserControlsOffsetManagerCib::HasAnimation() {
  return top_controls_animation_.IsInitialized() ||
         bottom_controls_animation_.IsInitialized();
}

void BrowserControlsOffsetManagerCib::OnBrowserControlsStateUpdated(
    BrowserControlsState constraints,
    BrowserControlsState current,
    bool animate) {}

void BrowserControlsOffsetManagerCib::OnBrowserControlsParamsChanged(
    bool animate_changes) {
  // The browser process positions the controls in visible heights (pixels), but
  // the LayerTree stores them as shown ratios, which depend on the heights.
  // When the heights change, recompute the ratio for the new height so that the
  // controls are still positioned at the same place. To recompute the shown
  // ratio, we use the visible height the controls are at: the animation's
  // current visible height while running, or the latest value the controls
  // animated to otherwise. This handles the heights and the targets
  // arriving in either order, e.g. the first heights arriving after the first
  // targets at startup, or the new heights for a height change arriving after
  // its animation.
  float top_ratio = TopControlsShownRatio();
  float bottom_ratio = BottomControlsShownRatio();
  if (top_visible_height_) {
    top_ratio =
        ShownRatio(*top_visible_height_, TopControlsHeight(), top_ratio);
  }
  if (bottom_visible_height_) {
    bottom_ratio = ShownRatio(*bottom_visible_height_, BottomControlsHeight(),
                              bottom_ratio);
  }
  SetShownRatios(top_ratio, bottom_ratio);
}

void BrowserControlsOffsetManagerCib::SetAnimation(
    const BrowserControlsAnimationParams& params) {
  CHECK(!params.duration.is_negative());
  ResetAnimations();

  // Animate the visible heights from where they are now. A control without
  // height can't be at a visible height yet, so start it from the visible
  // height the browser process last asked for so that the content still looks
  // like it's correctly moving with the current browser controls animation
  // (this case only applies if we start a second animation before the browser
  // controls params of the first arrives in the renderer.)
  const float top_start = TopControlsHeight() > 0.0f
                              ? ContentTopOffset()
                              : top_visible_height_.value_or(0.0f);
  const float bottom_start = BottomControlsHeight() > 0.0f
                                 ? ContentBottomOffset()
                                 : bottom_visible_height_.value_or(0.0f);
  const float top_target =
      std::max(0.0f, params.target_top_controls_visible_height);
  const float bottom_target =
      std::max(0.0f, params.target_bottom_controls_visible_height);

  const BrowserControlsAnimation::Curve curve(params.curve);
  StartAnimation(top_controls_animation_, top_start, top_target,
                 params.duration, curve);
  StartAnimation(bottom_controls_animation_, bottom_start, bottom_target,
                 params.duration, curve);
  // A control that doesn't animate is already at its target.
  top_visible_height_ =
      top_controls_animation_.IsInitialized() ? top_start : top_target;
  bottom_visible_height_ =
      bottom_controls_animation_.IsInitialized() ? bottom_start : bottom_target;

  if (HasAnimation()) {
    client().DidChangeBrowserControlsPosition();
  }
}

gfx::Vector2dF BrowserControlsOffsetManagerCib::SetTopControlsVisibleHeight(
    int visible_height) {
  NOTREACHED() << "Only valid with synchronous compositor";
}

void BrowserControlsOffsetManagerCib::ScrollBegin() {
  if (pinch_gesture_active_) {
    return;
  }
  last_reported_hint_.reset();
  snap_controller_.OnScrollBegin();
}

gfx::Vector2dF BrowserControlsOffsetManagerCib::ScrollBy(
    const gfx::Vector2dF& pending_delta,
    bool is_inertial) {
  // The controls never consume scroll. The delta only feeds the snap hint,
  // which decides when to snap the controls fully shown or hidden in the same
  // way as the snap animation in BrowserControlsOffsetManager.
  if (!pinch_gesture_active_) {
    ReportSnapHint(snap_controller_.OnScrollUpdate(pending_delta, is_inertial));
  }
  return pending_delta;
}

void BrowserControlsOffsetManagerCib::ScrollEnd(
    const gfx::Vector2dF& compensated_scroll_delta) {
  if (pinch_gesture_active_) {
    return;
  }
  ReportSnapHint(snap_controller_.OnScrollEnd());
}

void BrowserControlsOffsetManagerCib::PinchBegin() {
  DCHECK(!pinch_gesture_active_);
  pinch_gesture_active_ = true;
}

void BrowserControlsOffsetManagerCib::PinchEnd() {
  DCHECK(pinch_gesture_active_);
  // Pinch{Begin,End} always occur within the scope of Scroll{Begin,End}, so
  // return to a state expected by the remaining scroll sequence. Without the
  // reset, the first ScrollBy() after the pinch would compute a velocity
  // across the pinch gap from samples taken at a different page scale.
  pinch_gesture_active_ = false;
  ScrollBegin();
}

gfx::Vector2dF BrowserControlsOffsetManagerCib::Animate(
    base::TimeTicks monotonic_time) {
  const std::optional<float> top_visible_height =
      top_controls_animation_.Tick(monotonic_time);
  const std::optional<float> bottom_visible_height =
      bottom_controls_animation_.Tick(monotonic_time);
  if (!top_visible_height && !bottom_visible_height) {
    return gfx::Vector2dF();
  }
  if (top_visible_height) {
    top_visible_height_ = top_visible_height;
  }
  if (bottom_visible_height) {
    bottom_visible_height_ = bottom_visible_height;
  }

  // Counter-scroll the page by the change in the top controls visible height so
  // that the web contents stay in place on screen. The caller applies the
  // returned delta in this frame.
  const float old_content_top_offset = ContentTopOffset();
  SetShownRatios(
      top_visible_height ? ShownRatio(*top_visible_height, TopControlsHeight(),
                                      TopControlsShownRatio())
                         : TopControlsShownRatio(),
      bottom_visible_height
          ? ShownRatio(*bottom_visible_height, BottomControlsHeight(),
                       BottomControlsShownRatio())
          : BottomControlsShownRatio());
  return gfx::Vector2dF(0.0f, ContentTopOffset() - old_content_top_offset);
}

void BrowserControlsOffsetManagerCib::ResetAnimations() {
  // TODO(crbug.com/591869945): Decide which animations should jump to end on
  // reset. Browser controls move independently now, so browser controls and
  // page content might not jump in the same frame.
  top_controls_animation_.Reset();
  bottom_controls_animation_.Reset();
}

void BrowserControlsOffsetManagerCib::ReportSnapHint(
    std::optional<BrowserControlsSnapHint> hint) {
  if (!hint) {
    return;
  }
  // The controller produces a hint on every scroll update past the trigger
  // threshold. Only a change in action or in the finger-lifted state is new
  // information for the browser process.
  if (last_reported_hint_ && last_reported_hint_->action == hint->action &&
      last_reported_hint_->is_scroll_end_or_inertial ==
          hint->is_scroll_end_or_inertial) {
    return;
  }
  last_reported_hint_ = hint;
  client().ReportBrowserControlsSnapHint(*hint);
}

void BrowserControlsOffsetManagerCib::SetShownRatios(float top_ratio,
                                                     float bottom_ratio) {
  // Update the ranges first, since the ratios are clamped to them.
  top_max_shown_ratio_ = std::max(1.0f, top_ratio);
  bottom_max_shown_ratio_ = std::max(1.0f, bottom_ratio);
  client().SetCurrentBrowserControlsShownRatio(top_ratio, bottom_ratio);
}

}  // namespace cc
