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

namespace views {
class View;
}  // namespace views

namespace glic {

// The Ask Gemini button's Wayfinding cue: the button's Gemini-open highlight
// fades out.
class WayfindingCue : public gfx::AnimationDelegate {
 public:
  // `host` is the button the cue plays on; it must be non-null and outlive the
  // cue. The cue fades out the button's Gemini-open highlight by calling
  // `open_highlight_fade` with its opacity, ending at 0.
  WayfindingCue(views::View* host,
                base::RepeatingCallback<void(float)> open_highlight_fade);
  WayfindingCue(const WayfindingCue&) = delete;
  WayfindingCue& operator=(const WayfindingCue&) = delete;
  ~WayfindingCue() override;

  void Play();

  // Stops the cue where it is, without finishing it.
  void Stop();

  gfx::LinearAnimation& animation_for_testing() { return animation_; }

 private:
  // gfx::AnimationDelegate:
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;

  base::TimeDelta GetElapsed() const;
  void UpdateOpenHighlight();

  const raw_ref<views::View> host_;
  const base::RepeatingCallback<void(float)> open_highlight_fade_;
  gfx::LinearAnimation animation_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_UI_VIEWS_GLIC_WAYFINDING_CUE_H_
