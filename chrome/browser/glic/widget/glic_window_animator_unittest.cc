// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_window_animator.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/glic/widget/glic_view.h"
#include "chrome/browser/glic/widget/glic_widget.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/widget/widget_delegate.h"

namespace glic {
namespace {

class GlicWindowAnimatorTest : public ChromeViewsTestBase {
 public:
  GlicWindowAnimatorTest() = default;
  ~GlicWindowAnimatorTest() override = default;

  TestingProfile* profile() { return &profile_; }

 protected:
  struct TestWidget {
    std::unique_ptr<views::WidgetDelegate> delegate;
    std::unique_ptr<GlicWidget> widget;
  };

  TestWidget CreateTestGlicWidget(const gfx::Rect& bounds) {
    auto glic_view =
        std::make_unique<GlicView>(profile(), bounds.size(), nullptr);
    auto delegate =
        GlicWidget::CreateWidgetDelegate(std::move(glic_view), true);
    auto widget =
        GlicWidget::Create(delegate.get(), profile(), bounds, GetContext());
    widget->Show();
    return {.delegate = std::move(delegate), .widget = std::move(widget)};
  }

 private:
  TestingProfile profile_;
};

TEST_F(GlicWindowAnimatorTest,
       MaybeAnimateToTargetSizeNoOpWhenIdleAtTargetSize) {
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  auto [delegate, widget] = CreateTestGlicWidget(gfx::Rect(10, 10, 400, 400));
  GlicWindowAnimator animator(widget->GetWeakPtr(), base::DoNothing());

  const gfx::Size target_size(500, 450);
  base::test::TestFuture<void> resize_done;
  animator.AnimateSize(target_size, base::TimeDelta(),
                       resize_done.GetCallback());
  ASSERT_TRUE(resize_done.Wait());
  ASSERT_FALSE(animator.IsAnimating());
  ASSERT_EQ(widget->GetWindowBoundsInScreen().size(), target_size);

  animator.MaybeAnimateToTargetSize();
  EXPECT_FALSE(animator.IsAnimating());
  EXPECT_EQ(widget->GetWindowBoundsInScreen().size(), target_size);
}

TEST_F(GlicWindowAnimatorTest,
       MaybeAnimateToTargetSizeDoesNotRestartInFlightAnimation) {
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  auto [delegate, widget] = CreateTestGlicWidget(gfx::Rect(10, 10, 400, 400));
  GlicWindowAnimator animator(widget->GetWeakPtr(), base::DoNothing());

  const gfx::Size target_size(500, 450);
  base::test::TestFuture<void> resize_done;
  animator.AnimateSize(target_size, base::Milliseconds(200),
                       resize_done.GetCallback());
  task_environment()->FastForwardBy(base::Milliseconds(50));
  ASSERT_TRUE(animator.IsAnimating());
  ASSERT_NE(widget->GetWindowBoundsInScreen().size(), target_size);

  // Calling MaybeAnimateToTargetSize() while an animation to `target_size` is
  // already in flight must not restart or extend the animation to 300ms.
  animator.MaybeAnimateToTargetSize();
  EXPECT_TRUE(animator.IsAnimating());
  EXPECT_EQ(animator.GetCurrentTargetBounds().size(), target_size);

  // Total elapsed time reaches 220ms (> 200ms original duration, < 300ms
  // restarted duration).
  task_environment()->FastForwardBy(base::Milliseconds(170));
  EXPECT_FALSE(animator.IsAnimating());
  EXPECT_TRUE(resize_done.IsReady());
  EXPECT_EQ(widget->GetWindowBoundsInScreen().size(), target_size);
}

TEST_F(GlicWindowAnimatorTest,
       MaybeAnimateToTargetSizeAnimatesWhenBoundsDifferFromTarget) {
  gfx::ScopedAnimationDurationScaleMode normal_duration(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  auto [delegate, widget] = CreateTestGlicWidget(gfx::Rect(10, 10, 400, 400));
  GlicWindowAnimator animator(widget->GetWeakPtr(), base::DoNothing());

  const gfx::Size target_size(500, 450);
  base::test::TestFuture<void> resize_done;
  animator.AnimateSize(target_size, base::TimeDelta(),
                       resize_done.GetCallback());
  ASSERT_TRUE(resize_done.Wait());
  ASSERT_FALSE(animator.IsAnimating());
  ASSERT_EQ(widget->GetWindowBoundsInScreen().size(), target_size);

  const gfx::Size perturbed_size(420, 410);
  widget->SetSize(perturbed_size);
  ASSERT_EQ(widget->GetWindowBoundsInScreen().size(), perturbed_size);

  animator.MaybeAnimateToTargetSize();
  EXPECT_TRUE(animator.IsAnimating());
  EXPECT_EQ(animator.GetCurrentTargetBounds().size(), target_size);

  task_environment()->FastForwardBy(base::Milliseconds(350));
  EXPECT_FALSE(animator.IsAnimating());
  EXPECT_EQ(widget->GetWindowBoundsInScreen().size(), target_size);
}

}  // namespace
}  // namespace glic
