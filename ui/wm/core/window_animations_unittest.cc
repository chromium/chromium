// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/wm/core/window_animations.h"

#include <algorithm>
#include <memory>

#include "base/time/time.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/test/aura_test_base.h"
#include "ui/aura/test/test_windows.h"
#include "ui/aura/window.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animator.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_container_element.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/wm/core/transient_window_manager.h"
#include "ui/wm/core/transient_window_stacking_client.h"
#include "ui/wm/core/window_util.h"
#include "ui/wm/public/animation_host.h"

using aura::Window;
using ui::Layer;

namespace wm {
namespace {

template<typename T>int GetZPosition(const T* child) {
  const T* parent = child->parent();
  const std::vector<raw_ptr<T, DanglingUntriaged>> children =
      parent->children();
  auto iter = std::ranges::find(children, child);
  CHECK(iter != children.end());
  return iter - children.begin();
}

int GetWindowZPosition(const aura::Window* child) {
  return GetZPosition<aura::Window>(child);
}

int GetLayerZPosition(const ui::Layer* child) {
  return GetZPosition<ui::Layer>(child);
}

}  // namespace

class WindowAnimationsTest : public aura::test::AuraTestBase {
 public:
  WindowAnimationsTest() {}

  WindowAnimationsTest(const WindowAnimationsTest&) = delete;
  WindowAnimationsTest& operator=(const WindowAnimationsTest&) = delete;
};

TEST_F(WindowAnimationsTest, LayerTargetVisibility) {
  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});

  // Layer target visibility changes according to Show/Hide.
  window->Show();
  EXPECT_TRUE(window->layer()->GetTargetVisibility());
  window->Hide();
  EXPECT_FALSE(window->layer()->GetTargetVisibility());
  window->Show();
  EXPECT_TRUE(window->layer()->GetTargetVisibility());
}

TEST_F(WindowAnimationsTest, LayerTargetVisibility_AnimateShow) {
  // Tests that opacity is preserved at its target value and transform is reset
  // when only show animation is enabled.

  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
  SetWindowVisibilityAnimationTransition(window.get(), ANIMATE_SHOW);

  // Layer target visibility changes according to Show/Hide while retaining
  // full target opacity.
  window->Show();
  AnimateOnChildWindowVisibilityChanged(window.get(), true);
  EXPECT_TRUE(window->layer()->GetTargetVisibility());
  EXPECT_EQ(1, window->layer()->opacity());

  window->Hide();
  AnimateOnChildWindowVisibilityChanged(window.get(), false);
  EXPECT_FALSE(window->layer()->GetTargetVisibility());
  EXPECT_EQ(1, window->layer()->opacity());
  EXPECT_EQ(gfx::Transform(), window->layer()->transform());

  window->Show();
  AnimateOnChildWindowVisibilityChanged(window.get(), true);
  EXPECT_TRUE(window->layer()->GetTargetVisibility());
  EXPECT_EQ(1, window->layer()->opacity());
}

TEST_F(WindowAnimationsTest, LayerTargetVisibility_AnimateHide) {
  // Tests that hiding with animation preserves pre-hide opacity and resets
  // transform on the hidden window's recreated layer so showing without an
  // animation keeps the window opaque and untransformed.

  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
  SetWindowVisibilityAnimationTransition(window.get(), ANIMATE_HIDE);

  window->Show();
  AnimateOnChildWindowVisibilityChanged(window.get(), true);
  EXPECT_TRUE(window->layer()->GetTargetVisibility());
  EXPECT_EQ(1, window->layer()->opacity());
  EXPECT_EQ(gfx::Transform(), window->layer()->transform());

  window->Hide();
  AnimateOnChildWindowVisibilityChanged(window.get(), false);
  EXPECT_FALSE(window->layer()->GetTargetVisibility());
  EXPECT_EQ(1, window->layer()->opacity());
  EXPECT_EQ(gfx::Transform(), window->layer()->transform());

  window->Show();
  AnimateOnChildWindowVisibilityChanged(window.get(), true);
  EXPECT_TRUE(window->layer()->GetTargetVisibility());
  EXPECT_EQ(1, window->layer()->opacity());
  EXPECT_EQ(gfx::Transform(), window->layer()->transform());
}

TEST_F(WindowAnimationsTest, HideAnimationDetachLayers) {
  std::unique_ptr<aura::Window> parent =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});

  std::unique_ptr<aura::Window> other = aura::test::CreateTestWindow(
      {.parent = parent.get(), .bounds = {100, 100}, .window_id = 1});

  std::unique_ptr<aura::Window> animating_window = aura::test::CreateTestWindow(
      {.parent = parent.get(), .bounds = {100, 100}, .window_id = 2});
  SetWindowVisibilityAnimationTransition(animating_window.get(), ANIMATE_HIDE);

  EXPECT_EQ(0, GetWindowZPosition(other.get()));
  EXPECT_EQ(1, GetWindowZPosition(animating_window.get()));
  EXPECT_EQ(0, GetLayerZPosition(other->layer()));
  EXPECT_EQ(1, GetLayerZPosition(animating_window->layer()));

  {
    gfx::ScopedAnimationDurationScaleMode scale_mode(
        gfx::ScopedAnimationDurationScaleMode::FAST_DURATION);
    ui::Layer* animating_layer = animating_window->layer();

    animating_window->Hide();
    EXPECT_TRUE(AnimateOnChildWindowVisibilityChanged(
        animating_window.get(), false));
    EXPECT_TRUE(animating_layer->GetAnimator()->is_animating());
    EXPECT_FALSE(animating_layer->delegate());

    // Make sure the Hide animation create another layer, and both are in
    // the parent layer.
    EXPECT_NE(animating_window->layer(), animating_layer);
    EXPECT_TRUE(
        std::ranges::contains(parent->layer()->children(), animating_layer));
    EXPECT_TRUE(std::ranges::contains(parent->layer()->children(),
                                      animating_window->layer()));
    // Current layer must be already hidden.
    EXPECT_FALSE(animating_window->layer()->visible());

    EXPECT_EQ(1, GetWindowZPosition(animating_window.get()));
    EXPECT_EQ(1, GetLayerZPosition(animating_window->layer()));
    EXPECT_EQ(2, GetLayerZPosition(animating_layer));

    parent->StackChildAtTop(other.get());
    EXPECT_EQ(0, GetWindowZPosition(animating_window.get()));
    EXPECT_EQ(1, GetWindowZPosition(other.get()));

    EXPECT_EQ(0, GetLayerZPosition(animating_window->layer()));
    EXPECT_EQ(1, GetLayerZPosition(other->layer()));
    // Make sure the animating layer is on top.
    EXPECT_EQ(2, GetLayerZPosition(animating_layer));

    // Animating layer must be gone
    animating_layer->GetAnimator()->StopAnimating();
    EXPECT_FALSE(
        std::ranges::contains(parent->layer()->children(), animating_layer));
  }
}

TEST_F(WindowAnimationsTest, HideAnimationDetachLayersWithTransientChildren) {
  TransientWindowStackingClient transient_stacking_client;

  std::unique_ptr<aura::Window> parent =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});

  std::unique_ptr<aura::Window> other = aura::test::CreateTestWindow(
      {.parent = parent.get(), .bounds = {100, 100}, .window_id = 1});

  std::unique_ptr<aura::Window> animating_window = aura::test::CreateTestWindow(
      {.parent = parent.get(), .bounds = {100, 100}, .window_id = 2});
  SetWindowVisibilityAnimationTransition(animating_window.get(), ANIMATE_HIDE);

  std::unique_ptr<aura::Window> transient1 = aura::test::CreateTestWindow(
      {.parent = parent.get(), .bounds = {100, 100}, .window_id = 3});
  std::unique_ptr<aura::Window> transient2 = aura::test::CreateTestWindow(
      {.parent = parent.get(), .bounds = {100, 100}, .window_id = 4});

  TransientWindowManager::GetOrCreate(animating_window.get());
  AddTransientChild(animating_window.get(), transient1.get());
  AddTransientChild(animating_window.get(), transient2.get());

  EXPECT_EQ(0, GetWindowZPosition(other.get()));
  EXPECT_EQ(1, GetWindowZPosition(animating_window.get()));
  EXPECT_EQ(2, GetWindowZPosition(transient1.get()));
  EXPECT_EQ(3, GetWindowZPosition(transient2.get()));

  {
    gfx::ScopedAnimationDurationScaleMode scale_mode(
        gfx::ScopedAnimationDurationScaleMode::FAST_DURATION);
    ui::Layer* animating_layer = animating_window->layer();

    animating_window->Hide();
    EXPECT_TRUE(AnimateOnChildWindowVisibilityChanged(
        animating_window.get(), false));
    EXPECT_TRUE(animating_layer->GetAnimator()->is_animating());
    EXPECT_FALSE(animating_layer->delegate());

    EXPECT_EQ(1, GetWindowZPosition(animating_window.get()));
    EXPECT_EQ(2, GetWindowZPosition(transient1.get()));
    EXPECT_EQ(3, GetWindowZPosition(transient2.get()));

    EXPECT_EQ(1, GetLayerZPosition(animating_window->layer()));
    EXPECT_EQ(2, GetLayerZPosition(transient1->layer()));
    EXPECT_EQ(3, GetLayerZPosition(transient2->layer()));
    EXPECT_EQ(4, GetLayerZPosition(animating_layer));

    parent->StackChildAtTop(other.get());

    EXPECT_EQ(0, GetWindowZPosition(animating_window.get()));
    EXPECT_EQ(1, GetWindowZPosition(transient1.get()));
    EXPECT_EQ(2, GetWindowZPosition(transient2.get()));
    EXPECT_EQ(3, GetWindowZPosition(other.get()));

    EXPECT_EQ(0, GetLayerZPosition(animating_window->layer()));
    EXPECT_EQ(1, GetLayerZPosition(transient1->layer()));
    EXPECT_EQ(2, GetLayerZPosition(transient2->layer()));
    EXPECT_EQ(3, GetLayerZPosition(other->layer()));
    // Make sure the animating layer is on top of all windows.
    EXPECT_EQ(4, GetLayerZPosition(animating_layer));
  }
}

// A simple AnimationHost implementation for the NotifyHideCompleted test.
class NotifyHideCompletedAnimationHost : public AnimationHost {
 public:
  NotifyHideCompletedAnimationHost() : hide_completed_(false) {}

  NotifyHideCompletedAnimationHost(const NotifyHideCompletedAnimationHost&) =
      delete;
  NotifyHideCompletedAnimationHost& operator=(
      const NotifyHideCompletedAnimationHost&) = delete;

  ~NotifyHideCompletedAnimationHost() override {}

  // Overridden from AnimationHost:
  void OnWindowHidingAnimationCompleted() override { hide_completed_ = true; }

  void SetHostTransitionOffsets(const gfx::Vector2d& top_left,
                                const gfx::Vector2d& bottom_right) override {}

  bool hide_completed() const { return hide_completed_; }

 private:
  bool hide_completed_;
};

TEST_F(WindowAnimationsTest, NotifyHideCompleted) {
  NotifyHideCompletedAnimationHost animation_host;
  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
  SetAnimationHost(window.get(), &animation_host);
  wm::SetWindowVisibilityAnimationType(
      window.get(), WINDOW_VISIBILITY_ANIMATION_TYPE_FADE);
  AnimateOnChildWindowVisibilityChanged(window.get(), true);
  EXPECT_TRUE(window->layer()->visible());

  EXPECT_FALSE(animation_host.hide_completed());
  AnimateOnChildWindowVisibilityChanged(window.get(), false);
  EXPECT_TRUE(animation_host.hide_completed());
}

// The rotation animation for hiding a window should not leak the animation
// observer.
TEST_F(WindowAnimationsTest, RotateHideNoLeak) {
  gfx::ScopedAnimationDurationScaleMode scale_mode(
      gfx::ScopedAnimationDurationScaleMode::FAST_DURATION);

  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
  ui::Layer* animating_layer = window->layer();
  wm::SetWindowVisibilityAnimationType(window.get(),
                                       WINDOW_VISIBILITY_ANIMATION_TYPE_ROTATE);

  AnimateOnChildWindowVisibilityChanged(window.get(), true);
  AnimateOnChildWindowVisibilityChanged(window.get(), false);

  animating_layer->GetAnimator()->StopAnimating();
}

// The rotation animation for hiding a window should not crash with a zero
// duration.
TEST_F(WindowAnimationsTest, RotateHideNoCrashZeroDuration) {
  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
  wm::SetWindowVisibilityAnimationType(window.get(),
                                       WINDOW_VISIBILITY_ANIMATION_TYPE_ROTATE);

  AnimateOnChildWindowVisibilityChanged(window.get(), true);
  AnimateOnChildWindowVisibilityChanged(window.get(), false);
}

TEST_F(WindowAnimationsTest, RotateHideCreatesNewLayer) {
  gfx::ScopedAnimationDurationScaleMode scale_mode(
      gfx::ScopedAnimationDurationScaleMode::FAST_DURATION);

  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
  wm::SetWindowVisibilityAnimationType(window.get(),
                                       WINDOW_VISIBILITY_ANIMATION_TYPE_ROTATE);
  AnimateOnChildWindowVisibilityChanged(window.get(), true);
  window->layer()->GetAnimator()->StopAnimating();

  auto* original_layer = window->layer();
  AnimateOnChildWindowVisibilityChanged(window.get(), false);
  // The layer should have changed, as the Layer is cloned and detached.
  EXPECT_NE(original_layer, window->layer());
  // Need to stop the animation, otherwise there is a leak.
  original_layer->GetAnimator()->StopAnimating();
}

// The rotation animation for hiding a window should not crash when terminated
// by LayerAnimator::StopAnimating().
TEST_F(WindowAnimationsTest, RotateHideNoCrash) {
  gfx::ScopedAnimationDurationScaleMode scale_mode(
      gfx::ScopedAnimationDurationScaleMode::FAST_DURATION);

  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
  ui::Layer* animating_layer = window->layer();
  wm::SetWindowVisibilityAnimationType(window.get(),
                                       WINDOW_VISIBILITY_ANIMATION_TYPE_ROTATE);

  AnimateOnChildWindowVisibilityChanged(window.get(), true);
  window->layer()->GetAnimator()->Step(base::TimeTicks::Now() +
                                       base::Seconds(5));
  AnimateOnChildWindowVisibilityChanged(window.get(), false);
  animating_layer->GetAnimator()->StopAnimating();
}

// A hide animation animates the detached layer to opacity 0 while preserving
// pre-hide opacity (including custom opacity) on the window's recreated layer.
TEST_F(WindowAnimationsTest, HideAnimationPreservesOpacityOnRecreatedLayer) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  gfx::ScopedAnimationDurationScaleMode scale_mode(
      gfx::ScopedAnimationDurationScaleMode::FAST_DURATION);

  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
  SetWindowVisibilityAnimationType(window.get(),
                                   WINDOW_VISIBILITY_ANIMATION_TYPE_FADE);
  window->layer()->SetOpacity(0.5f);
  window->Show();

  ui::Layer* animating_layer = window->layer();
  window->Hide();
  EXPECT_TRUE(AnimateOnChildWindowVisibilityChanged(window.get(), false));
  EXPECT_NE(animating_layer, window->layer());
  EXPECT_EQ(0.0f, animating_layer->GetTargetOpacity());
  EXPECT_FALSE(window->layer()->visible());
  EXPECT_EQ(0.5f, window->layer()->opacity());

  animating_layer->GetAnimator()->StopAnimating();
}

// Showing a window after animations are disabled must keep its pre-hide
// opacity instead of remaining transparent from an earlier animated hide.
TEST_F(WindowAnimationsTest, ShowAfterHideWhenAnimationsDisabled) {
  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
  SetWindowVisibilityAnimationType(window.get(),
                                   WINDOW_VISIBILITY_ANIMATION_TYPE_FADE);
  window->Show();
  ASSERT_EQ(1.0f, window->layer()->opacity());

  {
    const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
    window->Hide();
    EXPECT_TRUE(AnimateOnChildWindowVisibilityChanged(window.get(), false));
    EXPECT_EQ(1.0f, window->layer()->opacity());
  }

  {
    const gfx::AnimationTestApi::RenderModeResetter disable_rich_animations =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
    window->Show();
    EXPECT_FALSE(AnimateOnChildWindowVisibilityChanged(window.get(), true));
    EXPECT_EQ(1.0f, window->layer()->opacity());
  }

  // A window with custom opacity keeps its opacity across an animated hide and
  // a disabled-animation show.
  std::unique_ptr<aura::Window> custom_opacity_window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 1});
  SetWindowVisibilityAnimationType(custom_opacity_window.get(),
                                   WINDOW_VISIBILITY_ANIMATION_TYPE_FADE);
  custom_opacity_window->layer()->SetOpacity(0.5f);
  custom_opacity_window->Show();
  {
    const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
    custom_opacity_window->Hide();
    EXPECT_TRUE(AnimateOnChildWindowVisibilityChanged(
        custom_opacity_window.get(), false));
    EXPECT_EQ(0.5f, custom_opacity_window->layer()->opacity());
  }

  custom_opacity_window->SetProperty(aura::client::kAnimationsDisabledKey,
                                     true);
  custom_opacity_window->Show();
  EXPECT_FALSE(
      AnimateOnChildWindowVisibilityChanged(custom_opacity_window.get(), true));
  EXPECT_EQ(0.5f, custom_opacity_window->layer()->opacity());
}

// Interrupting an `ANIMATE_SHOW`-only animation with `Hide()` must settle on
// target opacity and identity transform so a later disabled-animation show
// leaves the window visible and opaque.
TEST_F(WindowAnimationsTest, ShowOnlyTransitionPreservesOpacityWhenDisabled) {
  std::unique_ptr<aura::Window> window =
      aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
  SetWindowVisibilityAnimationType(window.get(),
                                   WINDOW_VISIBILITY_ANIMATION_TYPE_DROP);
  SetWindowVisibilityAnimationTransition(window.get(), ANIMATE_SHOW);

  {
    const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
    gfx::ScopedAnimationDurationScaleMode scale_mode(
        gfx::ScopedAnimationDurationScaleMode::FAST_DURATION);
    window->Show();
    EXPECT_TRUE(AnimateOnChildWindowVisibilityChanged(window.get(), true));
    ASSERT_TRUE(window->layer()->GetAnimator()->is_animating());

    window->Hide();
    EXPECT_FALSE(AnimateOnChildWindowVisibilityChanged(window.get(), false));
    EXPECT_EQ(1.0f, window->layer()->opacity());
    EXPECT_TRUE(window->layer()->transform().IsIdentity());
  }

  const gfx::AnimationTestApi::RenderModeResetter disable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  window->Show();
  EXPECT_FALSE(AnimateOnChildWindowVisibilityChanged(window.get(), true));
  EXPECT_EQ(1.0f, window->layer()->opacity());
  EXPECT_TRUE(window->layer()->transform().IsIdentity());
}

// Both animated and immediate `WINDOW_VISIBILITY_ANIMATION_TYPE_ROTATE` hides
// must preserve pre-hide opacity and identity transform on the hidden window.
TEST_F(WindowAnimationsTest, RotateHidePreservesOpacityWhenDisabled) {
  // Immediate rotate hide (skips `DetachAndRecreateLayers()`).
  {
    std::unique_ptr<aura::Window> window =
        aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 0});
    SetWindowVisibilityAnimationType(window.get(),
                                     WINDOW_VISIBILITY_ANIMATION_TYPE_ROTATE);
    window->Show();
    ASSERT_EQ(1.0f, window->layer()->opacity());

    {
      const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
          gfx::AnimationTestApi::SetRichAnimationRenderMode(
              gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
      ui::Layer* original_layer = window->layer();
      window->Hide();
      EXPECT_TRUE(AnimateOnChildWindowVisibilityChanged(window.get(), false));
      ASSERT_EQ(original_layer, window->layer());
      EXPECT_EQ(1.0f, window->layer()->opacity());
      EXPECT_TRUE(window->layer()->transform().IsIdentity());
    }

    const gfx::AnimationTestApi::RenderModeResetter disable_rich_animations =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
    window->Show();
    EXPECT_FALSE(AnimateOnChildWindowVisibilityChanged(window.get(), true));
    EXPECT_EQ(1.0f, window->layer()->opacity());
    EXPECT_TRUE(window->layer()->transform().IsIdentity());
  }

  // Animated rotate hide (uses `RotateHidingWindowAnimationObserver`).
  {
    std::unique_ptr<aura::Window> window =
        aura::test::CreateTestWindow({.bounds = {100, 100}, .window_id = 1});
    SetWindowVisibilityAnimationType(window.get(),
                                     WINDOW_VISIBILITY_ANIMATION_TYPE_ROTATE);
    window->Show();
    ASSERT_EQ(1.0f, window->layer()->opacity());

    {
      const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
          gfx::AnimationTestApi::SetRichAnimationRenderMode(
              gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
      gfx::ScopedAnimationDurationScaleMode scale_mode(
          gfx::ScopedAnimationDurationScaleMode::FAST_DURATION);
      ui::Layer* animating_layer = window->layer();
      window->Hide();
      EXPECT_TRUE(AnimateOnChildWindowVisibilityChanged(window.get(), false));
      ASSERT_NE(animating_layer, window->layer());
      EXPECT_EQ(0.0f, animating_layer->GetTargetOpacity());
      EXPECT_EQ(1.0f, window->layer()->opacity());
      EXPECT_TRUE(window->layer()->transform().IsIdentity());
      animating_layer->GetAnimator()->StopAnimating();
    }

    const gfx::AnimationTestApi::RenderModeResetter disable_rich_animations =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
    window->Show();
    EXPECT_FALSE(AnimateOnChildWindowVisibilityChanged(window.get(), true));
    EXPECT_EQ(1.0f, window->layer()->opacity());
    EXPECT_TRUE(window->layer()->transform().IsIdentity());
  }
}

}  // namespace wm
