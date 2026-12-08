// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/glic/wayfinding_cue.h"

#include <algorithm>
#include <utility>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "ui/gfx/geometry/cubic_bezier.h"
#include "ui/views/view.h"

namespace glic {

namespace {

// The button's Gemini-open highlight fades out over this long.
constexpr base::TimeDelta kHighlightFadeDuration = base::Seconds(1);

float Ease(const gfx::CubicBezier& curve,
           base::TimeDelta elapsed,
           base::TimeDelta duration) {
  return curve.Solve(std::clamp(elapsed / duration, 0.0, 1.0));
}

}  // namespace

WayfindingCue::WayfindingCue(
    views::View* host,
    base::RepeatingCallback<void(float)> open_highlight_fade)
    : host_(*host),
      open_highlight_fade_(std::move(open_highlight_fade)),
      animation_(kHighlightFadeDuration, 60, this) {}

WayfindingCue::~WayfindingCue() = default;

void WayfindingCue::Play() {
  animation_.Start();
  UpdateOpenHighlight();
}

void WayfindingCue::Stop() { animation_.Stop(); }

void WayfindingCue::UpdateOpenHighlight() {
  static const gfx::CubicBezier kHighlightFade(0.45, 0, 0.55, 1);
  const base::TimeDelta elapsed =
      animation_.is_animating() ? GetElapsed() : kHighlightFadeDuration;
  open_highlight_fade_.Run(
      1.0f - Ease(kHighlightFade, elapsed, kHighlightFadeDuration));
}

void WayfindingCue::AnimationProgressed(const gfx::Animation* animation) {
  UpdateOpenHighlight();
  host_->SchedulePaint();
}

void WayfindingCue::AnimationEnded(const gfx::Animation* animation) {
  UpdateOpenHighlight();
  host_->SchedulePaint();
}

base::TimeDelta WayfindingCue::GetElapsed() const {
  return kHighlightFadeDuration * animation_.GetCurrentValue();
}

}  // namespace glic
