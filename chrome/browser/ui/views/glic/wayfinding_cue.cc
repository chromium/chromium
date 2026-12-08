// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/glic/wayfinding_cue.h"

#include <algorithm>
#include <utility>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/geometry/cubic_bezier.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/geometry/transform_util.h"
#include "ui/views/view.h"

namespace glic {

namespace {

// The open icon fades out and the normal one fades in while both turn a
// quarter turn counterclockwise over this long, from the motion spec.
constexpr base::TimeDelta kSparkDuration = base::Milliseconds(350);
constexpr float kSparkTurnDegrees = 90.0f;

// How far the icons have turned, in degrees. The turn matches
// `gfx::Tween::ACCEL_LIN_DECEL_100` in the motion demo.
float GetSparkTurn(base::TimeDelta elapsed) {
  return kSparkTurnDegrees *
         gfx::Tween::CalculateValue(
             gfx::Tween::ACCEL_LIN_DECEL_100,
             std::clamp(elapsed / kSparkDuration, 0.0, 1.0));
}

// Turns `view` by `degrees` about its center. Positive is clockwise.
void Rotate(views::View& view, float degrees) {
  gfx::Transform turn;
  turn.Rotate(degrees);
  view.layer()->SetTransform(gfx::TransformAboutPivot(
      gfx::PointF(view.width() / 2.0f, view.height() / 2.0f), turn));
}

// The button's Gemini-open highlight fades out over this long.
constexpr base::TimeDelta kHighlightFadeDuration = base::Seconds(1);

float Ease(const gfx::CubicBezier& curve,
           base::TimeDelta elapsed,
           base::TimeDelta duration) {
  return curve.Solve(std::clamp(elapsed / duration, 0.0, 1.0));
}

// The ease-in-out both the highlight and the icons fade on.
float EaseInOut(base::TimeDelta elapsed, base::TimeDelta duration) {
  static const gfx::CubicBezier kEaseInOut(0.45, 0, 0.55, 1);
  return Ease(kEaseInOut, elapsed, duration);
}

// How long the whole cue lasts.
constexpr base::TimeDelta kTotalDuration =
    std::max(kSparkDuration, kHighlightFadeDuration);

}  // namespace

WayfindingCue::WayfindingCue(
    views::View* host,
    views::View* spark,
    views::View* open_spark,
    base::RepeatingCallback<void(float)> open_highlight_fade,
    base::RepeatingClosure on_turned)
    : host_(*host),
      spark_(*spark),
      open_spark_(*open_spark),
      open_highlight_fade_(std::move(open_highlight_fade)),
      on_turned_(std::move(on_turned)),
      animation_(kTotalDuration, 60, this) {}

WayfindingCue::~WayfindingCue() = default;

void WayfindingCue::Play() {
  animation_.Start();
  turning_ = true;
  UpdateOpenHighlight();
  UpdateSparks();
}

void WayfindingCue::Stop() {
  animation_.Stop();
  if (turning_) {
    EndTurn();
  }
}

void WayfindingCue::EndTurn() {
  turning_ = false;
  spark_->SetVisible(false);
  open_spark_->SetVisible(false);
  on_turned_.Run();
}

void WayfindingCue::UpdateOpenHighlight() {
  const base::TimeDelta elapsed =
      animation_.is_animating() ? GetElapsed() : kTotalDuration;
  open_highlight_fade_.Run(1.0f - EaseInOut(elapsed, kHighlightFadeDuration));
}

void WayfindingCue::AnimationProgressed(const gfx::Animation* animation) {
  UpdateOpenHighlight();
  UpdateSparks();
  host_->SchedulePaint();
}

void WayfindingCue::UpdateSparks() {
  if (!turning_) {
    return;
  }
  const base::TimeDelta elapsed =
      animation_.is_animating() ? GetElapsed() : kTotalDuration;
  if (elapsed >= kSparkDuration) {
    EndTurn();
    return;
  }
  if (gfx::Animation::PrefersReducedMotion()) {
    // The icons only crossfade, upright.
    spark_->layer()->SetTransform(gfx::Transform());
    open_spark_->layer()->SetTransform(gfx::Transform());
  } else {
    const float turn = GetSparkTurn(elapsed);
    // The normal icon turns into place as the open icon turns away.
    Rotate(*spark_, kSparkTurnDegrees - turn);
    Rotate(*open_spark_, -turn);
  }
  // The open icon fades out as the normal one fades in, on the same curve.
  const float fade = EaseInOut(elapsed, kSparkDuration);
  open_spark_->layer()->SetOpacity(1.0f - fade);
  spark_->layer()->SetOpacity(fade);
  open_spark_->SetVisible(true);
  spark_->SetVisible(true);
}

void WayfindingCue::AnimationEnded(const gfx::Animation* animation) {
  UpdateOpenHighlight();
  UpdateSparks();
  host_->SchedulePaint();
}

base::TimeDelta WayfindingCue::GetElapsed() const {
  return kTotalDuration * animation_.GetCurrentValue();
}

}  // namespace glic
