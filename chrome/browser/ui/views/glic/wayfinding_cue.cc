// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/glic/wayfinding_cue.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "cc/paint/paint_filter.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "third_party/skia/include/core/SkClipOp.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkPathMeasure.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/cubic_bezier.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/geometry/transform_util.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/view.h"

namespace glic {

namespace {

// The glow dims out by this long after the cue starts.
constexpr base::TimeDelta kTraceEnd = base::Milliseconds(850);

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

// The curve is fitted to the motion mock: a quick dip, a hold near a third,
// then out.
float GetTraceFade(base::TimeDelta elapsed) {
  // As the tail catches up, the trace dims out from this time to `kTraceEnd`.
  static constexpr base::TimeDelta kTraceFadeStart = base::Milliseconds(550);
  static const gfx::CubicBezier kTraceFade(0.5, 1, 1, 0.5);
  return 1.0f - Ease(kTraceFade, elapsed - kTraceFadeStart,
                     kTraceEnd - kTraceFadeStart);
}

// The button's outline, starting at the top center and going
// counterclockwise.
SkPath GetOutline(const SkRRect& shape) {
  const SkRect& r = shape.rect();
  const SkVector top_left = shape.radii(SkRRect::kUpperLeft_Corner);
  const SkVector bottom_left = shape.radii(SkRRect::kLowerLeft_Corner);
  const SkVector bottom_right = shape.radii(SkRRect::kLowerRight_Corner);
  const SkVector top_right = shape.radii(SkRRect::kUpperRight_Corner);
  SkPathBuilder builder;
  // Start on the top's straight edge, even when a corner is wider than half
  // the button. When the corners leave no straight edge, rounding can put its
  // ends in the wrong order, so start where the top-left corner ends.
  const SkScalar top_left_end = r.left() + top_left.x();
  const SkScalar top_right_start = r.right() - top_right.x();
  const SkScalar top_start =
      top_left_end < top_right_start
          ? std::clamp(r.centerX(), top_left_end, top_right_start)
          : top_left_end;
  builder.moveTo(top_start, r.top());
  builder.lineTo(r.left() + top_left.x(), r.top());
  builder.arcTo(SkRect::MakeLTRB(r.left(), r.top(), r.left() + 2 * top_left.x(),
                                 r.top() + 2 * top_left.y()),
                270, -90, /*forceMoveTo=*/false);
  builder.lineTo(r.left(), r.bottom() - bottom_left.y());
  builder.arcTo(SkRect::MakeLTRB(r.left(), r.bottom() - 2 * bottom_left.y(),
                                 r.left() + 2 * bottom_left.x(), r.bottom()),
                180, -90, /*forceMoveTo=*/false);
  builder.lineTo(r.right() - bottom_right.x(), r.bottom());
  builder.arcTo(SkRect::MakeLTRB(r.right() - 2 * bottom_right.x(),
                                 r.bottom() - 2 * bottom_right.y(), r.right(),
                                 r.bottom()),
                90, -90, /*forceMoveTo=*/false);
  builder.lineTo(r.right(), r.top() + top_right.y());
  builder.arcTo(SkRect::MakeLTRB(r.right() - 2 * top_right.x(), r.top(),
                                 r.right(), r.top() + 2 * top_right.y()),
                0, -90, /*forceMoveTo=*/false);
  builder.close();
  return builder.detach();
}

// How long the whole cue lasts.
constexpr base::TimeDelta kTotalDuration =
    std::max({kSparkDuration, kHighlightFadeDuration, kTraceEnd});

// The part of the button's outline the glow lights. `start` and `length` are
// fractions of the outline, counterclockwise from the top center.
struct TraceSpan {
  float start;
  float length;
  float opacity;
};

TraceSpan GetTraceSpan(base::TimeDelta elapsed, bool reduced_motion) {
  if (reduced_motion) {
    // A still trace along the top that fades in and out.
    const float opacity =
        std::sin(std::numbers::pi_v<float> *
                 std::clamp(elapsed / kTotalDuration, 0.0, 1.0));
    return {.start = 0.85f, .length = 0.3f, .opacity = opacity};
  }
  // The glow traces the button's outline counterclockwise like an After
  // Effects trim path: its leading end sweeps once around the outline, its
  // trailing end starts 400ms later and catches up, and the whole trace drifts
  // a bit further. Timings and easing are measured from the motion mock.
  static constexpr base::TimeDelta kLeadDuration = base::Milliseconds(1400);
  static constexpr base::TimeDelta kTailDelay = base::Milliseconds(400);
  static constexpr base::TimeDelta kTailDuration = base::Milliseconds(1100);
  static constexpr base::TimeDelta kDriftDuration = base::Milliseconds(600);
  // How far the ends travel and the trace drifts, as fractions of the outline.
  static constexpr float kTraceTravel = 1.05f;
  static constexpr float kTraceDrift = 0.45f;
  // Where the trace starts, as a fraction of the outline counterclockwise from
  // the top center. Negative is just right of the top center.
  static constexpr float kTraceStart = -0.15f;
  static const gfx::CubicBezier kTrace(0.25, 1, 0.5, 1);
  const float lead = kTraceTravel * Ease(kTrace, elapsed, kLeadDuration);
  const float tail =
      kTraceTravel * Ease(kTrace, elapsed - kTailDelay, kTailDuration);
  const float drift = kTraceDrift * Ease(kTrace, elapsed, kDriftDuration);
  return {.start = std::fmod(kTraceStart + drift + tail + 1.0f, 1.0f),
          .length = lead - tail,
          .opacity = GetTraceFade(elapsed)};
}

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

void WayfindingCue::Paint(gfx::Canvas& canvas, const SkRRect& shape) const {
  if (!animation_.is_animating()) {
    return;
  }
  // The glow is brightest at the button's edge and fades toward its center.
  // Strokes are centered on the edge and clipped to the button, so only their
  // inner half shows.
  static constexpr float kGlowWidth = 6.0f;
  static constexpr float kGlowBlur = 3.0f;
  // Peak opacity, so the colors stay soft.
  static constexpr float kMaxOpacity = 0.8f;
  // The trace is drawn in pieces so it can fade in at both ends.
  static constexpr int kTracePieces = 24;
  // The Gemini spark colors run left to right across the button.
  static constexpr std::array<SkColor, 4> kGeminiColors = {
      SkColorSetRGB(0x31, 0x86, 0xFF),  // Blue.
      SkColorSetRGB(0x17, 0xB8, 0x6D),  // Green.
      SkColorSetRGB(0xF4, 0xBF, 0x1A),  // Yellow.
      SkColorSetRGB(0xF2, 0x4B, 0x4E),  // Red.
  };
  static constexpr std::array<SkScalar, 4> kGeminiColorPositions = {
      0.1f, 0.5f, 0.72f, 0.95f};
  const base::TimeDelta elapsed = GetElapsed();

  const TraceSpan span =
      GetTraceSpan(elapsed, gfx::Animation::PrefersReducedMotion());
  if (span.length <= 0.0f || span.opacity <= 0.0f || shape.isEmpty()) {
    return;
  }

  // The trace and its blur are drawn into one layer, so the pieces blend. The
  // whole stroke is blurred before it's cut to the button's shape, so the glow
  // is brightest right at the edge.
  gfx::ScopedCanvas scoped_canvas(&canvas);
  canvas.sk_canvas()->clipRRect(shape, SkClipOp::kIntersect,
                                /*do_anti_alias=*/true);
  cc::PaintFlags blur;
  blur.setImageFilter(sk_make_sp<cc::BlurPaintFilter>(
      kGlowBlur, kGlowBlur, SkTileMode::kDecal, nullptr));
  canvas.sk_canvas()->saveLayer(blur);

  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setStrokeWidth(kGlowWidth);
  const std::array<SkPoint, 2> ends = {SkPoint::Make(shape.rect().left(), 0),
                                       SkPoint::Make(shape.rect().right(), 0)};
  std::array<SkColor4f, kGeminiColors.size()> colors;
  std::ranges::transform(kGeminiColors, colors.begin(), &SkColor4f::FromColor);
  flags.setShader(cc::PaintShader::MakeLinearGradient(
      ends.data(), colors.data(), kGeminiColorPositions.data(), colors.size(),
      SkTileMode::kClamp));

  SkPathMeasure outline(GetOutline(shape), /*forceClosed=*/true);
  const float outline_length = outline.getLength();
  for (int i = 0; i < kTracePieces; ++i) {
    const float from = static_cast<float>(i) / kTracePieces;
    const float to = static_cast<float>(i + 1) / kTracePieces;
    // Brightest in the middle of the trace, fading in at both ends.
    flags.setAlphaf(kMaxOpacity * span.opacity *
                    std::sin(std::numbers::pi_v<float> * (from + to) / 2));
    float start = std::fmod(span.start + span.length * from, 1.0f);
    float end = start + span.length * (to - from);
    SkPathBuilder piece;
    outline.getSegment(start * outline_length,
                       std::min(end, 1.0f) * outline_length, &piece,
                       /*startWithMoveTo=*/true);
    if (end > 1.0f) {
      outline.getSegment(0, (end - 1.0f) * outline_length, &piece,
                         /*startWithMoveTo=*/false);
    }
    canvas.sk_canvas()->drawPath(piece.detach(), flags);
  }
  canvas.sk_canvas()->restore();
}

void WayfindingCue::Stop() {
  if (animation_.is_animating()) {
    animation_.Stop();
    // Clears the glow.
    host_->SchedulePaint();
  }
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
