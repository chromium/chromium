// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_GLIC_WAYFINDING_CUE_H_
#define CHROME_BROWSER_UI_VIEWS_GLIC_WAYFINDING_CUE_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "ui/gfx/animation/animation_delegate.h"
#include "ui/gfx/animation/linear_animation.h"

class SkRRect;

namespace gfx {
class Canvas;
}  // namespace gfx

namespace views {
class View;
}  // namespace views

namespace glic {

// The Ask Gemini button's Wayfinding cue: the button's Gemini-open highlight
// fades out while its icon turns from the open icon to the normal one, and a
// glow in the four Gemini spark colors traces the button's inside edge
// counterclockwise. Under reduced motion the icons don't turn and the glow
// fades in and out without moving.
class WayfindingCue : public gfx::AnimationDelegate {
 public:
  // `host` is the button the cue plays on. The cue turns the button's icon
  // from `open_spark`, the icon it shows while Gemini is open, to `spark`, its
  // normal icon. Both need layers, and are hidden again before `on_turned`
  // runs, when the turn ends or the cue stops. `host`, `spark` and
  // `open_spark` must be non-null and outlive the cue. It fades out the
  // button's Gemini-open highlight by calling `open_highlight_fade` with its
  // opacity, ending at 0.
  WayfindingCue(views::View* host,
                views::View* spark,
                views::View* open_spark,
                base::RepeatingCallback<void(float)> open_highlight_fade,
                base::RepeatingClosure on_turned);
  WayfindingCue(const WayfindingCue&) = delete;
  WayfindingCue& operator=(const WayfindingCue&) = delete;
  ~WayfindingCue() override;

  void Play();

  bool is_animating() const { return animation_.is_animating(); }

  // Stops the cue where it is, without finishing it.
  void Stop();

  gfx::LinearAnimation& animation_for_testing() { return animation_; }
  views::View& spark_for_testing() { return *spark_; }
  views::View& open_spark_for_testing() { return *open_spark_; }

  // Paints the glow inside `shape`, the host's rounded outline.
  void Paint(gfx::Canvas& canvas, const SkRRect& shape) const;

 private:
  // gfx::AnimationDelegate:
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;

  base::TimeDelta GetElapsed() const;
  // Hides the turning icons and runs `on_turned_`.
  void EndTurn();
  void UpdateSparks();
  void UpdateOpenHighlight();

  const raw_ref<views::View> host_;
  const raw_ref<views::View> spark_;
  const raw_ref<views::View> open_spark_;
  const base::RepeatingCallback<void(float)> open_highlight_fade_;
  const base::RepeatingClosure on_turned_;
  bool turning_ = false;
  gfx::LinearAnimation animation_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_UI_VIEWS_GLIC_WAYFINDING_CUE_H_
