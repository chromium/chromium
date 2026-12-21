// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/time/time.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/layout/layout_manager_base.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"

namespace {

class MockAnimatingLayoutManagerDelegate
    : public TabCollectionAnimatingLayoutManager::Delegate {
 public:
  MOCK_METHOD(bool,
              ShouldAnimateOpacityForAddAndRemove,
              (const views::View&),
              (const, override));
  MOCK_METHOD(void, OnAnimationEnded, (), (override));
};

class MockAnimatingLayoutManagerController
    : public TabCollectionAnimatingLayoutManager::Controller {
 public:
  MockAnimatingLayoutManagerController() {
    ON_CALL(*this, ShouldAnimateLayout).WillByDefault(testing::Return(true));
    ON_CALL(*this, ShouldSuppressLayout).WillByDefault(testing::Return(false));
  }
  MOCK_METHOD(bool, IsDragging, (), (const, override));
  MOCK_METHOD(bool, IsViewDragging, (const views::View&), (const, override));
  MOCK_METHOD(bool, ShouldAnimateLayout, (), (const, override));
  MOCK_METHOD(bool, ShouldSuppressLayout, (), (const, override));
  MOCK_METHOD(void, InvalidateHoverState, (), (override));
};

class TestLayoutManager : public views::LayoutManagerBase {
 public:
  explicit TestLayoutManager(
      TabCollectionAnimatingLayoutManager::AnimationAxis axis,
      std::optional<int> fixed_height = std::nullopt)
      : axis_(axis), fixed_height_(fixed_height) {}
  ~TestLayoutManager() override = default;

  int calculate_proposed_layout_count() const {
    return calculate_proposed_layout_count_;
  }

 protected:
  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override {
    ++calculate_proposed_layout_count_;
    views::ProposedLayout layout;

    if (axis_ ==
        TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical) {
      // Place children at full width, starting from the top of the parent.
      int y = 0;
      const int child_width = size_bounds.width().value_or(100);
      for (const auto& child : host_view()->children()) {
        if (!IsChildIncludedInLayout(child, /*include_hidden=*/true)) {
          continue;
        }
        const int child_height = child->GetPreferredSize().height() > 0
                                     ? child->GetPreferredSize().height()
                                     : 20;
        layout.child_layouts.emplace_back(
            child, child->GetVisible(),
            gfx::Rect(0, y, child_width, child_height));
        y += child_height;
      }

      // Calculate the total height based on all child layouts.
      layout.host_size = gfx::Size(child_width, y);
    } else if (axis_ == TabCollectionAnimatingLayoutManager::AnimationAxis::
                            kHorizontalWrappingVertically) {
      // Place children horizontally within a fixed-width parent.
      int x = 0;
      for (const auto& child : host_view()->children()) {
        if (!IsChildIncludedInLayout(child, /*include_hidden=*/true)) {
          continue;
        }
        const int child_width = child->GetPreferredSize().width() > 0
                                    ? child->GetPreferredSize().width()
                                    : 20;
        layout.child_layouts.emplace_back(child, child->GetVisible(),
                                          gfx::Rect(x, 0, child_width, 100));
        x += child_width;
      }

      // Calculate host size with fixed bounded width and total height.
      layout.host_size = gfx::Size(size_bounds.width().value_or(100), 100);
    } else {
      // Place children at full height, starting from the left of the parent.
      int x = 0;
      for (const auto& child : host_view()->children()) {
        if (!IsChildIncludedInLayout(child, /*include_hidden=*/true)) {
          continue;
        }
        const int child_width = child->GetPreferredSize().width() > 0
                                    ? child->GetPreferredSize().width()
                                    : 20;
        layout.child_layouts.emplace_back(child, child->GetVisible(),
                                          gfx::Rect(x, 0, child_width, 100));
        x += child_width;
      }

      // Calculate the total width based on all child layouts.
      layout.host_size = gfx::Size(x, size_bounds.height().value_or(100));
    }
    if (fixed_height_.has_value()) {
      layout.host_size.set_height(*fixed_height_);
    }
    return layout;
  }

 private:
  TabCollectionAnimatingLayoutManager::AnimationAxis axis_;
  std::optional<int> fixed_height_;
  mutable int calculate_proposed_layout_count_ = 0;
};

class PaddedVerticalLayoutManager : public views::LayoutManagerBase {
 protected:
  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override {
    constexpr int kLeadingPadding = 12;
    views::ProposedLayout layout;
    const int available_width = size_bounds.width().value_or(0);
    const int child_width = std::max(0, available_width - kLeadingPadding);
    int y = 0;
    int max_width = kLeadingPadding;
    for (views::View* child : host_view()->children()) {
      if (!IsChildIncludedInLayout(child, /*include_hidden=*/true)) {
        continue;
      }
      layout.child_layouts.emplace_back(
          child, child->GetVisible(),
          gfx::Rect(kLeadingPadding, y, child_width, 30));
      y += 30;
      max_width = std::max(max_width, kLeadingPadding + child_width);
    }
    layout.host_size = gfx::Size(max_width, y);
    return layout;
  }
};

class EqualWidthGridLayoutManager : public views::LayoutManagerBase {
 public:
  EqualWidthGridLayoutManager() = default;
  ~EqualWidthGridLayoutManager() override = default;

 protected:
  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override {
    views::ProposedLayout layout;
    const int host_width = size_bounds.width().value_or(200);
    std::vector<views::View*> children;
    for (views::View* child : host_view()->children()) {
      if (IsChildIncludedInLayout(child, /*include_hidden=*/true)) {
        children.push_back(child);
      }
    }
    if (!children.empty()) {
      const int child_width = host_width / static_cast<int>(children.size());
      int x = 0;
      for (views::View* child : children) {
        layout.child_layouts.emplace_back(child, child->GetVisible(),
                                          gfx::Rect(x, 0, child_width, 100));
        x += child_width;
      }
    }
    layout.host_size = gfx::Size(host_width, 100);
    return layout;
  }
};

// Layout manager backed by an explicit list of live model children, matching
// how production containers omit pending-delete views from `target_layout_`.
class ModelChildrenLayoutManager : public views::LayoutManagerBase {
 public:
  explicit ModelChildrenLayoutManager(
      TabCollectionAnimatingLayoutManager::AnimationAxis axis)
      : axis_(axis) {}
  void SetModelChildren(std::vector<raw_ptr<views::View>> children) {
    model_children_ = std::move(children);
  }

 protected:
  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override {
    views::ProposedLayout layout;
    if (axis_ ==
        TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical) {
      int y = 0;
      const int width = size_bounds.width().value_or(200);
      for (views::View* child : model_children_) {
        const int h = child->GetPreferredSize().height();
        layout.child_layouts.emplace_back(child, true,
                                          gfx::Rect(0, y, width, h));
        y += h;
      }
      layout.host_size = gfx::Size(width, y);
    } else {
      int x = 0;
      for (views::View* child : model_children_) {
        const int w = child->GetPreferredSize().width();
        layout.child_layouts.emplace_back(child, true, gfx::Rect(x, 0, w, 100));
        x += w;
      }
      layout.host_size =
          gfx::Size(axis_ == TabCollectionAnimatingLayoutManager::
                                 AnimationAxis::kHorizontalWrappingVertically
                        ? size_bounds.width().value_or(x)
                        : x,
                    100);
    }
    return layout;
  }

 private:
  TabCollectionAnimatingLayoutManager::AnimationAxis axis_;
  std::vector<raw_ptr<views::View>> model_children_;
};

}  // namespace

class TabCollectionAnimatingLayoutManagerTest
    : public views::ViewsTestBase,
      public testing::WithParamInterface<
          std::tuple<bool,
                     TabCollectionAnimatingLayoutManager::AnimationAxis>> {
 public:
  TabCollectionAnimatingLayoutManagerTest()
      : views::ViewsTestBase(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~TabCollectionAnimatingLayoutManagerTest() override = default;

  // views::ViewsTestBase:
  void SetUp() override {
    views::ViewsTestBase::SetUp();

    // Force rich animation because these tests expect to see in-progress values
    // for animated properties. Even when scale mode is ZERO_DURATION the test
    // expects the animation to complete asynchronously.
    render_mode_lock_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
        gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);

    animation_mode_ = std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
        IsAnimationDurationEnabled()
            ? gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION
            : gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);

    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    host_view_ = widget_->SetContentsView(std::make_unique<views::View>());
    animation_coordinator_ = std::make_unique<
        TabCollectionAnimatingLayoutManager::AnimationCoordinator>(*host_view_);
    // Detach from the widget's compositor animation runner so animations are
    // driven deterministically by `MOCK_TIME` timers rather than asynchronous
    // GPU swap acks.
    animation_coordinator_->SetView(nullptr);
    layout_manager_delegate_ = std::make_unique<
        testing::NiceMock<MockAnimatingLayoutManagerDelegate>>();
    layout_manager_controller_ = std::make_unique<
        testing::NiceMock<MockAnimatingLayoutManagerController>>();
    layout_manager_ = host_view_->SetLayoutManager(
        std::make_unique<TabCollectionAnimatingLayoutManager>(
            std::make_unique<TestLayoutManager>(animation_axis()),
            *layout_manager_delegate_, *layout_manager_controller_,
            *animation_coordinator_, animation_axis()));
    widget_->Show();
  }
  void TearDown() override {
    layout_manager_ = nullptr;
    host_view_ = nullptr;
    widget_.reset();
    animation_coordinator_.reset();
    layout_manager_controller_.reset();
    layout_manager_delegate_.reset();
    animation_mode_.reset();
    views::ViewsTestBase::TearDown();
  }

  bool IsAnimationDurationEnabled() const { return std::get<0>(GetParam()); }
  TabCollectionAnimatingLayoutManager::AnimationAxis animation_axis() const {
    return std::get<1>(GetParam());
  }

  TabCollectionAnimatingLayoutManager* layout_manager() {
    return layout_manager_;
  }
  MockAnimatingLayoutManagerDelegate* layout_manager_delegate() {
    return layout_manager_delegate_.get();
  }
  MockAnimatingLayoutManagerController* layout_manager_controller() {
    return layout_manager_controller_.get();
  }
  TabCollectionAnimatingLayoutManager::AnimationCoordinator&
  animation_coordinator() {
    return *animation_coordinator_;
  }
  views::View* host_view() { return host_view_; }
  views::Widget* widget() { return widget_.get(); }

  void SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode mode) {
    render_mode_lock_.reset();
    render_mode_lock_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(mode);
  }

  // Safely sets the layout manager and updates the raw_ptr. This prevents
  // dangling pointers during teardown if the layout manager is replaced
  // mid-test.
  void SetLayoutManager(
      std::unique_ptr<TabCollectionAnimatingLayoutManager> layout_manager) {
    // Explicitly nullify the raw_ptr before the old layout manager is destroyed
    // by View::SetLayoutManagerImpl(...) to avoid triggering a UAF DanglingPtr
    // crash
    layout_manager_ = nullptr;
    layout_manager_ = host_view_->SetLayoutManager(std::move(layout_manager));
  }

 private:
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      render_mode_lock_;
  std::unique_ptr<gfx::ScopedAnimationDurationScaleMode> animation_mode_;
  std::unique_ptr<MockAnimatingLayoutManagerDelegate> layout_manager_delegate_;
  std::unique_ptr<MockAnimatingLayoutManagerController>
      layout_manager_controller_;
  std::unique_ptr<TabCollectionAnimatingLayoutManager::AnimationCoordinator>
      animation_coordinator_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::View> host_view_;
  raw_ptr<TabCollectionAnimatingLayoutManager> layout_manager_;
};

TEST_P(TabCollectionAnimatingLayoutManagerTest, AddChild) {
  const bool is_vertical =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical;

  // Setup the Widget's container view bounds.
  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  widget()->LayoutRootViewIfNecessary();

  const auto add_child_and_animate_to_target = [&]() {
    // Add an empty child.
    auto* const child =
        host_view()->AddChildView(std::make_unique<views::View>());

    // Trigger an initial layout.
    host_view()->InvalidateLayout();
    widget()->LayoutRootViewIfNecessary();

    // Size along animation axis should start at 0 with empty bounds.
    if (is_vertical) {
      EXPECT_EQ(child->height(), 0);
    } else {
      EXPECT_EQ(child->width(), 0);
    }
    EXPECT_TRUE(child->bounds().IsEmpty());

    // Expect callback when animation ends.
    EXPECT_CALL(*layout_manager_delegate(), OnAnimationEnded());

    // Advance time such that the animation has time to complete.
    task_environment()->FastForwardBy(base::Seconds(1));

    // Ensure final layout is applied.
    widget()->LayoutRootViewIfNecessary();

    return child;
  };

  // Add the first child, verify it animates to target bounds.
  const auto* child1 = add_child_and_animate_to_target();
  EXPECT_EQ(child1->bounds(),
            is_vertical ? gfx::Rect(0, 0, 100, 20) : gfx::Rect(0, 0, 20, 100));

  // Add another child, verify it also animates to target bounds.
  const auto* child2 = add_child_and_animate_to_target();
  EXPECT_EQ(child2->bounds(), is_vertical ? gfx::Rect(0, 20, 100, 20)
                                          : gfx::Rect(20, 0, 20, 100));
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       PreferredSizeDuringSwapAnimation) {
  // Use standard duration for frame-by-frame observation.
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  // Setup the layout manager and initial child views.
  SetLayoutManager(std::make_unique<TabCollectionAnimatingLayoutManager>(
      std::make_unique<TestLayoutManager>(animation_axis()),
      *layout_manager_delegate(), *layout_manager_controller(),
      animation_coordinator(), animation_axis(),
      /*animate_host_size=*/true));

  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  auto* const child1 =
      host_view()->AddChildView(std::make_unique<views::View>());
  auto* const child2 =
      host_view()->AddChildView(std::make_unique<views::View>());
  widget()->LayoutRootViewIfNecessary();

  // Advance time such that the initial add animation has time to complete.
  task_environment()->FastForwardBy(base::Seconds(1));

  const int expected_size =
      animation_axis() == TabCollectionAnimatingLayoutManager::AnimationAxis::
                              kHorizontalWrappingVertically
          ? 100
          : 40;

  // Swap tabs.
  host_view()->ReorderChildView(child2, 0);
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  // Ensures preferred size remains stable during the swap animation.
  // The animation duration is 200ms, so we poll 19 times in 10ms steps (up to
  // 190ms) to observe in-progress frames before the animation completes at
  // 200ms.
  for (int i = 0; i < 19; ++i) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();

    ASSERT_TRUE(layout_manager()->is_animating());

    // Verify stability at every frame along the animation axis.
    if (animation_axis() ==
            TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical ||
        animation_axis() == TabCollectionAnimatingLayoutManager::AnimationAxis::
                                kHorizontalWrappingVertically) {
      EXPECT_EQ(layout_manager()->GetPreferredSize(host_view()).height(),
                expected_size);
    } else {
      EXPECT_EQ(layout_manager()->GetPreferredSize(host_view()).width(),
                expected_size);
    }
  }

  // Advance time to allow the swap animation to reach its final state.
  task_environment()->FastForwardBy(base::Seconds(1));

  // Verify final state.
  EXPECT_FALSE(layout_manager()->is_animating());
  if (animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical) {
    EXPECT_EQ(layout_manager()->GetPreferredSize(host_view()).height(),
              expected_size);
    EXPECT_EQ(child2->bounds(), gfx::Rect(0, 0, 100, 20));
    EXPECT_EQ(child1->bounds(), gfx::Rect(0, 20, 100, 20));
  } else if (animation_axis() ==
             TabCollectionAnimatingLayoutManager::AnimationAxis::
                 kHorizontalWrappingVertically) {
    EXPECT_EQ(layout_manager()->GetPreferredSize(host_view()).height(),
              expected_size);
    EXPECT_EQ(child2->bounds(), gfx::Rect(0, 0, 20, 100));
    EXPECT_EQ(child1->bounds(), gfx::Rect(20, 0, 20, 100));
  } else {
    EXPECT_EQ(layout_manager()->GetPreferredSize(host_view()).width(),
              expected_size);
    EXPECT_EQ(child2->bounds(), gfx::Rect(0, 0, 20, 100));
    EXPECT_EQ(child1->bounds(), gfx::Rect(20, 0, 20, 100));
  }
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       AnimationCoordinatorSynchronizesMidAnimationJoin) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  const bool is_vertical =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical;

  testing::NiceMock<MockAnimatingLayoutManagerDelegate> second_delegate;
  auto second_host = std::make_unique<views::View>();
  auto* second_layout_manager = second_host->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()),
          second_delegate, *layout_manager_controller(),
          animation_coordinator(), animation_axis()));

  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  second_host->SetBounds(0, 0, 100, 100);
  widget()->LayoutRootViewIfNecessary();
  views::test::RunScheduledLayout(second_host.get());
  while (layout_manager()->is_animating() ||
         second_layout_manager->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
    views::test::RunScheduledLayout(second_host.get());
  }

  // Start an animation on the first manager and advance until the animation
  // coordinator is mid-flight (< kResetAnimationThreshold).
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  while (animation_coordinator().current_offset() == 0.0) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
  }

  ASSERT_TRUE(layout_manager()->is_animating());
  ASSERT_FALSE(second_layout_manager->is_animating());
  ASSERT_GT(animation_coordinator().current_offset(), 0.0);
  ASSERT_LT(animation_coordinator().current_offset(), 0.8);

  // In the same UI turn, add a child to both managers. Both should synchronize
  // to the current animation coordinator offset and progress in lockstep.
  auto* child_a = host_view()->AddChildView(std::make_unique<views::View>());
  auto* child_b = second_host->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  second_host->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  views::test::RunScheduledLayout(second_host.get());

  EXPECT_TRUE(layout_manager()->is_animating());
  EXPECT_TRUE(second_layout_manager->is_animating());
  EXPECT_EQ(animation_coordinator().starting_offset(),
            animation_coordinator().current_offset());

  while (layout_manager()->is_animating() ||
         second_layout_manager->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
    views::test::RunScheduledLayout(second_host.get());

    // Both managers must remain in lockstep at every tick and finish on the
    // exact same tick.
    EXPECT_EQ(layout_manager()->is_animating(),
              second_layout_manager->is_animating());
    if (is_vertical) {
      EXPECT_EQ(child_a->height(), child_b->height());
    } else {
      EXPECT_NEAR(child_a->width(), child_b->width(), 1);
    }
  }

  EXPECT_EQ(is_vertical ? child_a->height() : child_a->width(), 20);
  EXPECT_EQ(is_vertical ? child_b->height() : child_b->width(), 20);
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       AnimationCoordinatorSynchronizesResetAboveThreshold) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  const bool is_vertical =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical;

  testing::NiceMock<MockAnimatingLayoutManagerDelegate> second_delegate;
  auto second_host = std::make_unique<views::View>();
  auto* second_layout_manager = second_host->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()),
          second_delegate, *layout_manager_controller(),
          animation_coordinator(), animation_axis()));

  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  second_host->SetBounds(0, 0, 100, 100);
  widget()->LayoutRootViewIfNecessary();
  views::test::RunScheduledLayout(second_host.get());
  while (layout_manager()->is_animating() ||
         second_layout_manager->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
    views::test::RunScheduledLayout(second_host.get());
  }

  // Start an animation on the first manager and advance until the animation
  // coordinator is past `kResetAnimationThreshold` (0.8).
  auto* child_a = host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  while (animation_coordinator().current_offset() <= 0.8) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
  }

  ASSERT_TRUE(layout_manager()->is_animating());
  ASSERT_GT(animation_coordinator().current_offset(), 0.8);
  const int size_before_reset =
      is_vertical ? child_a->height() : child_a->width();
  ASSERT_GT(size_before_reset, 0);

  // Trigger a new animation on the second manager. This resets the animation
  // coordinator to 0.0, and the first manager must re-baseline its starting
  // layout to its current interpolated state rather than jumping backward to 0.
  second_host->AddChildView(std::make_unique<views::View>());
  second_host->InvalidateLayout();
  views::test::RunScheduledLayout(second_host.get());
  widget()->LayoutRootViewIfNecessary();

  EXPECT_EQ(animation_coordinator().current_offset(), 0.0);
  EXPECT_EQ(animation_coordinator().starting_offset(), 0.0);
  EXPECT_GE(is_vertical ? child_a->height() : child_a->width(),
            size_before_reset);

  while (layout_manager()->is_animating() ||
         second_layout_manager->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
    views::test::RunScheduledLayout(second_host.get());
  }

  EXPECT_FALSE(layout_manager()->is_animating());
  EXPECT_FALSE(second_layout_manager->is_animating());
  EXPECT_EQ(is_vertical ? child_a->height() : child_a->width(), 20);
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       AnimationCoordinatorSurvivesChildManagerDestruction) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  testing::NiceMock<MockAnimatingLayoutManagerDelegate> second_delegate;
  auto second_host = std::make_unique<views::View>();
  second_host->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()),
          second_delegate, *layout_manager_controller(),
          animation_coordinator(), animation_axis()));

  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  second_host->SetBounds(0, 0, 100, 100);
  host_view()->AddChildView(std::make_unique<views::View>());
  second_host->AddChildView(std::make_unique<views::View>());
  widget()->LayoutRootViewIfNecessary();
  views::test::RunScheduledLayout(second_host.get());

  while (animation_coordinator().current_offset() == 0.0) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
    views::test::RunScheduledLayout(second_host.get());
  }
  ASSERT_TRUE(layout_manager()->is_animating());

  // Destroy the second host and its layout manager mid-animation.
  second_host.reset();
  EXPECT_TRUE(layout_manager()->is_animating());

  while (layout_manager()->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
  }
  EXPECT_FALSE(layout_manager()->is_animating());
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       StopAnimationNotifiesOnAnimationEnded) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  widget()->LayoutRootViewIfNecessary();

  // Add a child to start an animation.
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());

  // Resize along the cross-axis mid-animation, which triggers `StopAnimation()`
  // and should synchronously notify the delegate that the animation ended.
  EXPECT_CALL(*layout_manager_delegate(), OnAnimationEnded()).Times(1);
  widget()->SetBounds(gfx::Rect(0, 0, 150, 150));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_FALSE(layout_manager()->is_animating());
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       StationaryChildInMovingNestedContainerHasZeroJitter) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  const bool is_vertical =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical;

  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));

  // Create a leading tab with an odd size (21px) so 50% progress produces
  // half-integer offsets (-10.5 vs +10.5) that would otherwise round in the
  // same positive direction and cause +1px screen jitter on stationary views.
  auto* leading_tab =
      host_view()->AddChildView(std::make_unique<views::View>());
  leading_tab->SetPreferredSize(gfx::Size(21, 21));

  testing::NiceMock<MockAnimatingLayoutManagerDelegate> group_delegate;
  auto* group_view = host_view()->AddChildView(std::make_unique<views::View>());
  auto* group_layout_manager = group_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()), group_delegate,
          *layout_manager_controller(), animation_coordinator(),
          animation_axis()));

  group_view->AddChildView(std::make_unique<views::View>());
  auto* stationary_tab =
      group_view->AddChildView(std::make_unique<views::View>());

  host_view()->InvalidateLayout();
  group_view->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  ASSERT_EQ(is_vertical ? group_view->bounds().y() : group_view->bounds().x(),
            21);
  ASSERT_EQ(
      is_vertical ? stationary_tab->bounds().y() : stationary_tab->bounds().x(),
      20);

  // Move `leading_tab` into `group_view` after the header: `group_view` shifts
  // in `host_view()` from 21 to 0 (-21px) and expands from 40 to 61, while
  // `stationary_tab` shifts inside `group_view` from 20 to 41 (+21px).
  group_view->AddChildViewAt(host_view()->RemoveChildViewT(leading_tab), 1);
  group_view->InvalidateLayout();
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  // Step through the animation (including a mid-animation interruption on the
  // parent container at step 10) and verify `stationary_tab` remains at exact
  // position 41 in `host_view()` with 0px jitter.
  int step = 0;
  while (layout_manager()->is_animating() ||
         group_layout_manager->is_animating()) {
    if (step == 10) {
      host_view()->AddChildView(std::make_unique<views::View>());
      host_view()->InvalidateLayout();
      widget()->LayoutRootViewIfNecessary();
    }

    task_environment()->FastForwardBy(base::Milliseconds(5));
    widget()->LayoutRootViewIfNecessary();

    const int group_pos =
        is_vertical ? group_view->bounds().y() : group_view->bounds().x();
    const int stationary_pos_in_group = is_vertical
                                            ? stationary_tab->bounds().y()
                                            : stationary_tab->bounds().x();
    EXPECT_EQ(group_pos + stationary_pos_in_group, 41) << "at step " << step;
    ++step;
  }

  EXPECT_GT(step, 20);
  EXPECT_EQ(is_vertical ? group_view->bounds().y() : group_view->bounds().x(),
            0);
  EXPECT_EQ(
      is_vertical ? stationary_tab->bounds().y() : stationary_tab->bounds().x(),
      41);
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       ReparentedChildInMovingNestedContainerHasNoParabolicOvershoot) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  const bool is_vertical =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical;

  widget()->SetBounds(gfx::Rect(0, 0, 200, 200));

  // Create a 100px leading tab before `group_view` (which has a 20px header).
  // When `leading_tab` is reparented into `group_view`, `group_view` shifts by
  // -100px while `leading_tab` moves by a net +20px in `host_view()`. Without
  // converting `kAnimationStartBounds` relative to `group_view`'s starting
  // bounds, `leading_tab` would parabolically overshoot to 36px before
  // reversing back to 20px.
  auto* leading_tab =
      host_view()->AddChildView(std::make_unique<views::View>());
  leading_tab->SetPreferredSize(gfx::Size(100, 100));

  testing::NiceMock<MockAnimatingLayoutManagerDelegate> group_delegate;
  auto* group_view = host_view()->AddChildView(std::make_unique<views::View>());
  auto* group_layout_manager = group_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()), group_delegate,
          *layout_manager_controller(), animation_coordinator(),
          animation_axis()));
  group_view->AddChildView(std::make_unique<views::View>());

  host_view()->InvalidateLayout();
  group_view->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  ASSERT_EQ(is_vertical ? leading_tab->bounds().y() : leading_tab->bounds().x(),
            0);
  ASSERT_EQ(is_vertical ? group_view->bounds().y() : group_view->bounds().x(),
            100);

  const gfx::Rect previous_bounds_in_screen = leading_tab->GetBoundsInScreen();
  group_layout_manager->AnimateAndReparentView(
      host_view()->RemoveChildViewT(leading_tab), previous_bounds_in_screen);
  group_view->InvalidateLayout();
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  int prev_pos_in_host = 0;
  int step = 0;
  while (layout_manager()->is_animating() ||
         group_layout_manager->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(5));
    widget()->LayoutRootViewIfNecessary();

    const int group_pos =
        is_vertical ? group_view->bounds().y() : group_view->bounds().x();
    const int tab_pos_in_group =
        is_vertical ? leading_tab->bounds().y() : leading_tab->bounds().x();
    const int pos_in_host = group_pos + tab_pos_in_group;

    EXPECT_GE(pos_in_host, prev_pos_in_host) << "at step " << step;
    EXPECT_LE(pos_in_host, 20) << "at step " << step;
    prev_pos_in_host = pos_in_host;
    ++step;
  }

  EXPECT_GT(step, 20);
  EXPECT_EQ(prev_pos_in_host, 20);
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       ReparentedChildInNewMovingNestedContainerHasNoParabolicOvershoot) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  const bool is_vertical =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical;

  widget()->SetBounds(gfx::Rect(0, 0, 200, 200));

  // Create a 100px leading tab before `group_view` (which has a 20px header).
  // When `leading_tab` is reparented into `group_view`, `group_view` shifts by
  // -100px while `leading_tab` moves by a net +20px in `host_view()`. Without
  // converting `kAnimationStartBounds` relative to `group_view`'s starting
  // bounds, `leading_tab` would parabolically overshoot to 36px before
  // reversing back to 20px.
  auto* leading_tab =
      host_view()->AddChildView(std::make_unique<views::View>());
  leading_tab->SetPreferredSize(gfx::Size(100, 100));

  // Additionally, we need to create another tab after the position where we
  // intend to add the group view. Otherwise, the value of adding_views_start_x_
  // for the group view will be 0, meaning that the group will not move at all,
  // resulting in a false positive for this test.
  auto* trailing_tab =
      host_view()->AddChildView(std::make_unique<views::View>());
  trailing_tab->SetPreferredSize(gfx::Size(100, 100));

  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  ASSERT_FALSE(layout_manager()->is_animating());
  ASSERT_EQ(is_vertical ? leading_tab->bounds().y() : leading_tab->bounds().x(),
            0);
  ASSERT_EQ(
      is_vertical ? trailing_tab->bounds().y() : trailing_tab->bounds().x(),
      100);

  testing::NiceMock<MockAnimatingLayoutManagerDelegate> group_delegate;
  auto* group_view =
      host_view()->AddChildViewAt(std::make_unique<views::View>(), 1);
  auto* group_layout_manager = group_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          // In horizontal tabs, tab group views have a fixed height. Make our
          // mock tab group view also report a fixed height, otherwise during
          // the initial layout pass, a cross-axis resize will stop it from
          // animating.
          std::make_unique<TestLayoutManager>(
              animation_axis(), animation_axis() ==
                                        TabCollectionAnimatingLayoutManager::
                                            AnimationAxis::kHorizontal
                                    ? std::optional<int>(41)
                                    : std::nullopt),
          group_delegate, *layout_manager_controller(), animation_coordinator(),
          animation_axis()));
  auto* header = group_view->AddChildView(std::make_unique<views::View>());

  const gfx::Rect previous_bounds_in_screen = leading_tab->GetBoundsInScreen();
  group_layout_manager->AnimateAndReparentView(
      host_view()->RemoveChildViewT(leading_tab), previous_bounds_in_screen);
  group_view->InvalidateLayout();
  host_view()->InvalidateLayout();
  if (is_vertical) {
    // Even before the initial layout pass updates `group_view->width()`, the
    // nested group layout manager should use its target width from the parent
    // container so children start at full width instead of 0.
    EXPECT_EQ(group_layout_manager->target_layout()
                  .GetLayoutFor(header)
                  ->bounds.width(),
              200);
    EXPECT_EQ(group_layout_manager->target_layout()
                  .GetLayoutFor(leading_tab)
                  ->bounds.width(),
              200);
  }
  widget()->LayoutRootViewIfNecessary();

  int prev_pos_in_host = 0;
  int step = 0;
  while (layout_manager()->is_animating() ||
         group_layout_manager->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(5));
    widget()->LayoutRootViewIfNecessary();

    const int group_pos =
        is_vertical ? group_view->bounds().y() : group_view->bounds().x();
    const int tab_pos_in_group =
        is_vertical ? leading_tab->bounds().y() : leading_tab->bounds().x();
    const int pos_in_host = group_pos + tab_pos_in_group;

    EXPECT_GE(pos_in_host, prev_pos_in_host) << "at step " << step;
    EXPECT_LE(pos_in_host, 20) << "at step " << step;
    prev_pos_in_host = pos_in_host;
    ++step;
  }

  EXPECT_GT(step, 20);
  EXPECT_EQ(prev_pos_in_host, 20);
}

TEST_P(TabCollectionAnimatingLayoutManagerTest, ShouldAnimateLayout) {
  if (!IsAnimationDurationEnabled()) {
    GTEST_SKIP();
  }
  ON_CALL(*layout_manager_controller(), ShouldAnimateLayout)
      .WillByDefault(testing::Return(false));

  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  widget()->LayoutRootViewIfNecessary();

  // When `ShouldAnimateLayout()` is false, new layouts snap immediately to
  // target without animating.
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  EXPECT_FALSE(layout_manager()->is_animating());

  // Once `ShouldAnimateLayout()` is true, a new layout starts an animation.
  ON_CALL(*layout_manager_controller(), ShouldAnimateLayout)
      .WillByDefault(testing::Return(true));

  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  EXPECT_TRUE(layout_manager()->is_animating());
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       NestedContainerRecalculatesTargetTopDownOnChildInvalidation) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  // Simulates a parent container (`UnpinnedTabContainerView`) that allocates
  // target bounds to a nested container (`TabGroupView`) during the parent's
  // target layout calculation. When a child is added to the nested container,
  // `OnLayoutChanged()` fires on the nested container first (bottom-up), but
  // defers `RecalculateTarget()` until invalidation bubbles up to the parent
  // so targets are recalculated in a single top-down pass.
  class ParentContainerLayoutManager : public views::LayoutManagerBase {
   public:
    explicit ParentContainerLayoutManager(std::vector<std::string>* order)
        : order_(order) {}

   protected:
    views::ProposedLayout CalculateProposedLayout(
        const views::SizeBounds& size_bounds) const override {
      if (size_bounds.width().is_bounded()) {
        order_->push_back("parent");
      }
      views::ProposedLayout layout;
      int x = 0;
      for (views::View* child : host_view()->children()) {
        const int width = child->GetPreferredSize().width();
        layout.child_layouts.emplace_back(child, child->GetVisible(),
                                          gfx::Rect(x, 0, width, 100));
        x += width;
      }
      layout.host_size = gfx::Size(x, 100);
      return layout;
    }

   private:
    raw_ptr<std::vector<std::string>> order_;
  };

  class ProportionalGroupLayoutManager : public views::LayoutManagerBase {
   public:
    explicit ProportionalGroupLayoutManager(std::vector<std::string>* order)
        : order_(order) {}

   protected:
    views::ProposedLayout CalculateProposedLayout(
        const views::SizeBounds& size_bounds) const override {
      if (size_bounds.width().is_bounded()) {
        order_->push_back("group");
      }
      views::ProposedLayout layout;
      const size_t count = host_view()->children().size();
      if (count == 0) {
        return layout;
      }
      const int preferred_width = static_cast<int>(count) * 20;
      const int available_width = size_bounds.width().value_or(preferred_width);
      const int child_width = available_width / static_cast<int>(count);
      int x = 0;
      for (views::View* child : host_view()->children()) {
        layout.child_layouts.emplace_back(child, child->GetVisible(),
                                          gfx::Rect(x, 0, child_width, 100));
        x += child_width;
      }
      layout.host_size = gfx::Size(available_width, 100);
      return layout;
    }

   private:
    raw_ptr<std::vector<std::string>> order_;
  };

  widget()->SetBounds(gfx::Rect(0, 0, 200, 100));

  // Register an unrelated sibling container on the same coordinator to verify
  // it is not recalculated when `group_view` is invalidated.
  testing::NiceMock<MockAnimatingLayoutManagerDelegate> sibling_delegate;
  auto sibling_host = std::make_unique<views::View>();
  auto* sibling_layout_manager = sibling_host->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(
              TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal),
          sibling_delegate, *layout_manager_controller(),
          animation_coordinator(),
          TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal));
  sibling_host->SetBounds(0, 0, 100, 100);
  views::test::RunScheduledLayout(sibling_host.get());
  auto* sibling_target_layout = static_cast<TestLayoutManager*>(
      sibling_layout_manager->target_layout_manager());

  std::vector<std::string> target_calculation_order;
  testing::NiceMock<MockAnimatingLayoutManagerDelegate> group_delegate;

  auto* group_view = host_view()->AddChildView(std::make_unique<views::View>());
  SetLayoutManager(std::make_unique<TabCollectionAnimatingLayoutManager>(
      std::make_unique<ParentContainerLayoutManager>(&target_calculation_order),
      *layout_manager_delegate(), *layout_manager_controller(),
      animation_coordinator(),
      TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal));

  auto* group_layout_manager = group_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<ProportionalGroupLayoutManager>(
              &target_calculation_order),
          group_delegate, *layout_manager_controller(), animation_coordinator(),
          TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal));

  auto* child1 = group_view->AddChildView(std::make_unique<views::View>());
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  ASSERT_EQ(layout_manager()->target_layout().GetLayoutFor(group_view)->bounds,
            gfx::Rect(0, 0, 20, 100));
  ASSERT_EQ(group_layout_manager->target_layout().GetLayoutFor(child1)->bounds,
            gfx::Rect(0, 0, 20, 100));

  target_calculation_order.clear();
  const int sibling_count_before =
      sibling_target_layout->calculate_proposed_layout_count();

  // Adding `child2` to `group_view` triggers `group_view`'s `OnLayoutChanged()`
  // first, which defers target recalculation until invalidation bubbles up to
  // `host_view()`. `PropagateRecalculateTarget()` then runs once top-down
  // ("parent" then "group"), updating `group_view`'s target width in the
  // parent to 40 before `group_view` calculates its target layout, and
  // skipping the unrelated `sibling_host`.
  auto* child2 = group_view->AddChildView(std::make_unique<views::View>());
  EXPECT_THAT(target_calculation_order,
              testing::ElementsAre("parent", "group"));
  EXPECT_EQ(sibling_target_layout->calculate_proposed_layout_count(),
            sibling_count_before);
  EXPECT_EQ(layout_manager()->target_layout().GetLayoutFor(group_view)->bounds,
            gfx::Rect(0, 0, 40, 100));
  EXPECT_EQ(group_layout_manager->target_layout().GetLayoutFor(child1)->bounds,
            gfx::Rect(0, 0, 20, 100));
  EXPECT_EQ(group_layout_manager->target_layout().GetLayoutFor(child2)->bounds,
            gfx::Rect(20, 0, 20, 100));

  // Stepping through animation ticks should not trigger additional target
  // recalculations on either the parent or nested group container.
  target_calculation_order.clear();
  while (layout_manager()->is_animating() ||
         group_layout_manager->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
  }
  EXPECT_THAT(target_calculation_order, testing::IsEmpty());
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       LayoutSkipsRecalculateTargetDuringAnimationUnlessSizeBoundsChange) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  widget()->LayoutRootViewIfNecessary();

  auto* test_layout = static_cast<TestLayoutManager*>(
      layout_manager()->target_layout_manager());

  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());

  const int count_after_start = test_layout->calculate_proposed_layout_count();
  int frames = 0;
  while (layout_manager()->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(5));
    widget()->LayoutRootViewIfNecessary();
    ++frames;
  }
  EXPECT_GT(frames, 10);
  // `LayoutImpl()` should not recalculate the target layout on animation ticks
  // when available `SizeBounds` are unchanged.
  EXPECT_EQ(test_layout->calculate_proposed_layout_count(), count_after_start);

  // Resizing the widget changes `GetAvailableHostSize()`, which should cause
  // `LayoutImpl()` to recalculate the target layout without `InvalidateLayout`.
  widget()->SetBounds(gfx::Rect(0, 0, 150, 100));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_GT(test_layout->calculate_proposed_layout_count(), count_after_start);
}

// Layers are shared with other holders (e.g. tab dragging) through
// AcquireViewLayer(). Finishing a layout animation releases only the layout
// manager's reference, so the layer survives while another holder remains.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       AnimationEndKeepsLayerHeldByAnotherHolder) {
  // Opt children into add/remove opacity animations so the layout manager
  // layers them, as the production containers do.
  ON_CALL(*layout_manager_delegate(), ShouldAnimateOpacityForAddAndRemove)
      .WillByDefault(testing::Return(true));
  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  widget()->LayoutRootViewIfNecessary();

  const auto finish_animation = [&]() {
    task_environment()->FastForwardBy(base::Seconds(1));
    widget()->LayoutRootViewIfNecessary();
    ASSERT_FALSE(layout_manager()->is_animating());
  };

  // Adding a child starts an opacity animation, which layers the child.
  auto* const child1 =
      host_view()->AddChildView(std::make_unique<views::View>());
  ASSERT_NE(child1->layer(), nullptr);
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  // Another holder takes a reference mid-animation.
  AcquireViewLayer(child1);
  finish_animation();
  EXPECT_NE(child1->layer(), nullptr);
  ReleaseViewLayer(child1);
  EXPECT_EQ(child1->layer(), nullptr);

  // A child that is already held by another holder when added keeps its layer
  // after the add animation completes.
  auto child2_owned = std::make_unique<views::View>();
  AcquireViewLayer(child2_owned.get());
  auto* const child2 = host_view()->AddChildView(std::move(child2_owned));
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  finish_animation();
  EXPECT_NE(child2->layer(), nullptr);
  ReleaseViewLayer(child2);
  EXPECT_EQ(child2->layer(), nullptr);

  // Without another holder, the layer is released when the animation ends.
  auto* const child3 =
      host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  finish_animation();
  EXPECT_EQ(child3->layer(), nullptr);
}

// Layout animations only drive the opacity of layers they acquired. A layer
// held by another holder (e.g. a focus transition fade) keeps the opacity that
// holder set, both across a non-animating retarget and while the layout manager
// animates the child's bounds.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       DoesNotDriveOpacityOfLayerHeldByAnotherHolder) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  auto* const child =
      host_view()->AddChildView(std::make_unique<views::View>());
  child->SetPreferredSize(gfx::Size(20, 20));
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_FALSE(layout_manager()->is_animating());
  ASSERT_EQ(child->layer(), nullptr);

  AcquireViewLayer(child);
  child->layer()->SetOpacity(0.5f);

  // Non-animating retarget (e.g. while a focus transition drives the layout):
  // `RecalculateTarget()` snaps via `InterpolateLayout(1.0)` and must not snap
  // the externally held layer back to opaque.
  ON_CALL(*layout_manager_controller(), ShouldAnimateLayout)
      .WillByDefault(testing::Return(false));
  child->SetPreferredSize(gfx::Size(40, 40));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_FALSE(layout_manager()->is_animating());
  EXPECT_EQ(child->layer()->opacity(), 0.5f);
  ON_CALL(*layout_manager_controller(), ShouldAnimateLayout)
      .WillByDefault(testing::Return(true));

  // Animating: the child is a "moved" view for the duration of a bounds
  // animation, which must not snap it to opaque either.
  child->SetPreferredSize(gfx::Size(60, 60));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());
  EXPECT_EQ(child->layer()->opacity(), 0.5f);
  task_environment()->FastForwardBy(base::Milliseconds(50));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(child->layer()->opacity(), 0.5f);

  // Negative control: once the layer is handed to the layout animation, it is
  // treated as layout-animation-held and snapped to opaque.
  TabCollectionAnimatingLayoutManager::HoldLayerWhileParentAnimates(child);
  task_environment()->FastForwardBy(base::Milliseconds(50));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(child->layer()->opacity(), 1.0f);

  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_FALSE(layout_manager()->is_animating());

  ReleaseViewLayer(child);
  EXPECT_EQ(child->layer(), nullptr);
}

// A holder releasing its reference while the parent is mid-animation (e.g. a
// drag ending as the dropped view slides into place) can hand the layer to the
// layout animation so it survives until that animation ends.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       HoldLayerWhileParentAnimatesKeepsLayerUntilAnimationEnds) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  auto* const child =
      host_view()->AddChildView(std::make_unique<views::View>());
  child->SetPreferredSize(gfx::Size(20, 20));
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_FALSE(layout_manager()->is_animating());
  ASSERT_EQ(child->layer(), nullptr);

  // With no animation in flight, the hand-off is a no-op and releasing the
  // only reference destroys the layer immediately.
  AcquireViewLayer(child);
  TabCollectionAnimatingLayoutManager::HoldLayerWhileParentAnimates(child);
  ReleaseViewLayer(child);
  EXPECT_EQ(child->layer(), nullptr);

  // Start a bounds animation. The layout manager takes no layer reference for
  // a resized child, so the holder's reference is the only one.
  AcquireViewLayer(child);
  child->SetPreferredSize(gfx::Size(60, 60));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());

  TabCollectionAnimatingLayoutManager::HoldLayerWhileParentAnimates(child);
  ReleaseViewLayer(child);
  EXPECT_NE(child->layer(), nullptr);

  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_FALSE(layout_manager()->is_animating());
  EXPECT_EQ(child->layer(), nullptr);
}

// A child that is added and then removed before its add animation completes is
// prepared for two animations, but the layout manager holds only one layer
// reference for it.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       AddThenRemoveMidAnimationHoldsSingleLayerReference) {
  ON_CALL(*layout_manager_delegate(), ShouldAnimateOpacityForAddAndRemove)
      .WillByDefault(testing::Return(true));
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  auto* const child =
      host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());
  ASSERT_NE(child->layer(), nullptr);

  layout_manager()->AnimateAndDestroyChildView(child);
  ASSERT_NE(child->layer(), nullptr);

  // Removing the child releases the layout manager's single reference, which
  // must bring the count to zero and destroy the layer.
  std::unique_ptr<views::View> removed = host_view()->RemoveChildViewT(child);
  EXPECT_EQ(removed->layer(), nullptr);

  // Recalculate the target layout now that the child is gone, as production
  // callers do after reparenting, so no later layout pass applies a target
  // that still references `removed`. Then let the in-flight animation finish
  // before `removed` is destroyed.
  host_view()->InvalidateLayout();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_FALSE(layout_manager()->is_animating());
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       SuppressLayoutRemovesImmediatelyAndRecalculatesOnceOnInvalidate) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  auto* const child1 =
      host_view()->AddChildView(std::make_unique<views::View>());
  auto* const child2 =
      host_view()->AddChildView(std::make_unique<views::View>());
  auto* const child3 =
      host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_FALSE(layout_manager()->is_animating());

  auto* test_layout = static_cast<TestLayoutManager*>(
      layout_manager()->target_layout_manager());
  ON_CALL(*layout_manager_controller(), ShouldAnimateLayout)
      .WillByDefault(testing::Return(false));
  ON_CALL(*layout_manager_controller(), ShouldSuppressLayout)
      .WillByDefault(testing::Return(true));
  animation_coordinator().CancelAllAnimations();
  const int layout_count_during_suppression =
      test_layout->calculate_proposed_layout_count();

  layout_manager()->AnimateAndDestroyChildView(child1);
  layout_manager()->AnimateAndDestroyChildView(child2);

  EXPECT_THAT(host_view()->children(), testing::ElementsAre(child3));
  EXPECT_FALSE(layout_manager()->is_animating());
  EXPECT_FALSE(animation_coordinator().IsAnimating());
  EXPECT_EQ(test_layout->calculate_proposed_layout_count(),
            layout_count_during_suppression);

  ON_CALL(*layout_manager_controller(), ShouldAnimateLayout)
      .WillByDefault(testing::Return(true));
  ON_CALL(*layout_manager_controller(), ShouldSuppressLayout)
      .WillByDefault(testing::Return(false));
  animation_coordinator().InvalidateAllManagers();
  EXPECT_EQ(test_layout->calculate_proposed_layout_count(),
            layout_count_during_suppression + 1);
  EXPECT_NE(layout_manager()->target_layout().GetLayoutFor(child3), nullptr);
  EXPECT_EQ(layout_manager()->target_layout().child_layouts.size(), 1u);

  // Adding a child after suppression ends animates normally again.
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  EXPECT_TRUE(layout_manager()->is_animating());
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       CancelAllAnimationsEndsActiveAnimationsAndRemovesPendingDeleteNested) {
  ON_CALL(*layout_manager_delegate(), ShouldAnimateOpacityForAddAndRemove)
      .WillByDefault(testing::Return(true));
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));

  testing::NiceMock<MockAnimatingLayoutManagerDelegate> nested_delegate;
  auto* const nested_host =
      host_view()->AddChildView(std::make_unique<views::View>());
  nested_host->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()),
          nested_delegate, *layout_manager_controller(),
          animation_coordinator(), animation_axis()));
  auto* const surviving_child =
      host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());
  ASSERT_NE(surviving_child->layer(), nullptr);

  // Mark the nested container as pending deletion while both are mid-animation
  // so CancelAllAnimations() destroys a registered manager during iteration.
  layout_manager()->AnimateAndDestroyChildView(nested_host);
  views::ViewTracker nested_tracker(nested_host);

  ON_CALL(*layout_manager_controller(), ShouldAnimateLayout)
      .WillByDefault(testing::Return(false));
  ON_CALL(*layout_manager_controller(), ShouldSuppressLayout)
      .WillByDefault(testing::Return(true));
  EXPECT_CALL(*layout_manager_delegate(), OnAnimationEnded()).Times(1);
  animation_coordinator().CancelAllAnimations();

  EXPECT_EQ(nested_tracker.view(), nullptr);
  EXPECT_EQ(surviving_child->layer(), nullptr);
  EXPECT_FALSE(layout_manager()->is_animating());
  EXPECT_FALSE(animation_coordinator().IsAnimating());

  // Adding or reparenting views while animations are disabled must not allocate
  // layers.
  auto* const added_while_suppressed =
      host_view()->AddChildView(std::make_unique<views::View>());
  EXPECT_EQ(added_while_suppressed->layer(), nullptr);
  auto reparented_owned = std::make_unique<views::View>();
  views::View* const reparented_raw = reparented_owned.get();
  layout_manager()->AnimateAndReparentView(std::move(reparented_owned),
                                           gfx::Rect(0, 0, 20, 20));
  EXPECT_EQ(reparented_raw->layer(), nullptr);

  ON_CALL(*layout_manager_controller(), ShouldAnimateLayout)
      .WillByDefault(testing::Return(true));
  ON_CALL(*layout_manager_controller(), ShouldSuppressLayout)
      .WillByDefault(testing::Return(false));
  animation_coordinator().InvalidateAllManagers();
  EXPECT_THAT(host_view()->children(),
              testing::ElementsAre(surviving_child, added_while_suppressed,
                                   reparented_raw));
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       InvalidateAllManagersInvalidatesSurvivingNestedWithUnchangedBounds) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  const bool is_vertical =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical;
  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));

  testing::NiceMock<MockAnimatingLayoutManagerDelegate> nested_delegate;
  auto* const nested_host =
      host_view()->AddChildView(std::make_unique<views::View>());
  auto* const nested_layout_manager = nested_host->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()),
          nested_delegate, *layout_manager_controller(),
          animation_coordinator(), animation_axis()));
  auto* const child1 =
      nested_host->AddChildView(std::make_unique<views::View>());
  auto* const child2 =
      nested_host->AddChildView(std::make_unique<views::View>());

  host_view()->InvalidateLayout();
  nested_host->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_FALSE(nested_layout_manager->is_animating());

  const gfx::Rect nested_bounds_before = nested_host->bounds();
  ASSERT_EQ(is_vertical ? child1->bounds().y() : child1->bounds().x(), 0);
  ASSERT_EQ(is_vertical ? child2->bounds().y() : child2->bounds().x(), 20);

  // Reorder children inside `nested_host` so its outer bounds stay unchanged,
  // then advance one frame so `needs_layout_` is cleared while children sit at
  // intermediate bounds.
  nested_host->ReorderChildView(child2, 0);
  nested_host->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Milliseconds(50));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(nested_layout_manager->is_animating());
  ASSERT_EQ(nested_host->bounds(), nested_bounds_before);
  ASSERT_GT(is_vertical ? child2->bounds().y() : child2->bounds().x(), 0);
  ASSERT_LT(is_vertical ? child2->bounds().y() : child2->bounds().x(), 20);

  animation_coordinator().CancelAllAnimations();
  animation_coordinator().InvalidateAllManagers();
  widget()->LayoutRootViewIfNecessary();

  EXPECT_FALSE(nested_layout_manager->is_animating());
  EXPECT_EQ(nested_host->bounds(), nested_bounds_before);
  EXPECT_EQ(is_vertical ? child2->bounds().y() : child2->bounds().x(), 0);
  EXPECT_EQ(is_vertical ? child1->bounds().y() : child1->bounds().x(), 20);
}

TEST_P(
    TabCollectionAnimatingLayoutManagerTest,
    AnimationStateChangedCallbackNotifiesStartAndEndWithoutMidRetargetPulse) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  widget()->LayoutRootViewIfNecessary();
  std::vector<bool> states;
  base::CallbackListSubscription subscription =
      animation_coordinator().RegisterOnAnimationStateChangedCallback(
          base::BindLambdaForTesting([&states](bool is_animating) {
            states.push_back(is_animating);
          }));

  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  EXPECT_THAT(states, testing::ElementsAre(true));

  // Retarget below `kResetAnimationThreshold` (0.8) while still early.
  while (animation_coordinator().current_offset() == 0.0) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
  }
  ASSERT_LE(animation_coordinator().current_offset(), 0.8);
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  EXPECT_THAT(states, testing::ElementsAre(true));

  // Retarget above `kResetAnimationThreshold` (0.8) so the coordinator resets
  // and restarts the slide animation without emitting an idle pulse.
  while (animation_coordinator().current_offset() <= 0.85) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
  }
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  EXPECT_THAT(states, testing::ElementsAre(true));

  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  EXPECT_THAT(states, testing::ElementsAre(true, false));

  // Resizing along the cross-axis triggers `StopAnimation()`.
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());
  widget()->SetBounds(gfx::Rect(0, 0, 150, 150));
  widget()->LayoutRootViewIfNecessary();

  EXPECT_THAT(states, testing::ElementsAre(true, false, true, false));
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       AnimationStateChangedCallbackHandlesReducedMotionSynchronously) {
  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  widget()->LayoutRootViewIfNecessary();
  std::vector<bool> states;
  base::CallbackListSubscription subscription =
      animation_coordinator().RegisterOnAnimationStateChangedCallback(
          base::BindLambdaForTesting([&states](bool is_animating) {
            states.push_back(is_animating);
          }));

  SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  EXPECT_FALSE(layout_manager()->is_animating());
  EXPECT_THAT(states, testing::ElementsAre(true, false));
}

TEST_P(TabCollectionAnimatingLayoutManagerTest,
       AnimationStateStaysTrueUntilLastManagerStopsOrUnregisters) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  widget()->SetBounds(gfx::Rect(0, 0, 100, 100));
  widget()->LayoutRootViewIfNecessary();

  testing::NiceMock<MockAnimatingLayoutManagerDelegate> extra_delegate;
  auto extra_host = std::make_unique<views::View>();
  auto* const extra_manager = extra_host->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()), extra_delegate,
          *layout_manager_controller(), animation_coordinator(),
          animation_axis()));
  extra_host->SetBounds(0, 0, 100, 100);
  views::test::RunScheduledLayout(extra_host.get());
  task_environment()->FastForwardBy(base::Seconds(1));
  views::test::RunScheduledLayout(extra_host.get());
  ASSERT_FALSE(extra_manager->is_animating());

  std::vector<bool> states;
  base::CallbackListSubscription subscription =
      animation_coordinator().RegisterOnAnimationStateChangedCallback(
          base::BindLambdaForTesting([&states](bool is_animating) {
            states.push_back(is_animating);
          }));

  // Unregistering a non-animating manager emits no notifications.
  {
    testing::NiceMock<MockAnimatingLayoutManagerDelegate> idle_delegate;
    auto idle_host = std::make_unique<views::View>();
    idle_host->SetLayoutManager(
        std::make_unique<TabCollectionAnimatingLayoutManager>(
            std::make_unique<TestLayoutManager>(animation_axis()),
            idle_delegate, *layout_manager_controller(),
            animation_coordinator(), animation_axis()));
    idle_host->SetBounds(0, 0, 100, 100);
    views::test::RunScheduledLayout(idle_host.get());
    task_environment()->FastForwardBy(base::Seconds(1));
    views::test::RunScheduledLayout(idle_host.get());
    states.clear();
  }
  EXPECT_THAT(states, testing::IsEmpty());

  // Animate both hosts; stopping `extra_host` via cross-axis resize must keep
  // the coordinator active while `host_view()` still animates.
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  extra_host->AddChildView(std::make_unique<views::View>());
  extra_host->InvalidateLayout();
  views::test::RunScheduledLayout(extra_host.get());
  ASSERT_TRUE(layout_manager()->is_animating());
  ASSERT_TRUE(extra_manager->is_animating());
  ASSERT_THAT(states, testing::ElementsAre(true));

  extra_host->SetBounds(0, 0, 150, 150);
  views::test::RunScheduledLayout(extra_host.get());
  EXPECT_FALSE(extra_manager->is_animating());
  EXPECT_TRUE(layout_manager()->is_animating());
  EXPECT_THAT(states, testing::ElementsAre(true));

  // Unregistering `extra_host` while `host_view()` still animates also keeps
  // the coordinator active until `host_view()` finishes.
  extra_host->AddChildView(std::make_unique<views::View>());
  extra_host->InvalidateLayout();
  views::test::RunScheduledLayout(extra_host.get());
  ASSERT_TRUE(extra_manager->is_animating());
  extra_host.reset();
  EXPECT_THAT(states, testing::ElementsAre(true));

  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_THAT(states, testing::ElementsAre(true, false));

  // Unregistering the sole animating manager transitions back to idle.
  auto sole_host = std::make_unique<views::View>();
  sole_host->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()), extra_delegate,
          *layout_manager_controller(), animation_coordinator(),
          animation_axis()));
  sole_host->SetBounds(0, 0, 100, 100);
  views::test::RunScheduledLayout(sole_host.get());
  task_environment()->FastForwardBy(base::Seconds(1));
  views::test::RunScheduledLayout(sole_host.get());
  states.clear();

  sole_host->AddChildView(std::make_unique<views::View>());
  sole_host->InvalidateLayout();
  views::test::RunScheduledLayout(sole_host.get());
  ASSERT_THAT(states, testing::ElementsAre(true));

  sole_host.reset();
  EXPECT_THAT(states, testing::ElementsAre(true, false));

  // Canceling animations mid-flight transitions back to idle so listeners
  // release any animation-scoped locks if close-all is later canceled.
  states.clear();
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  ASSERT_THAT(states, testing::ElementsAre(true));

  animation_coordinator().CancelAllAnimations();
  EXPECT_THAT(states, testing::ElementsAre(true, false));
  animation_coordinator().InvalidateAllManagers();
}

// Removing a nested animating child drops it from its parent's cached target
// layout immediately during `ViewRemoved()`, before the removed view is
// destroyed.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       RemovingNestedChildDropsItFromParentTargetLayoutImmediately) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  widget()->SetBounds(gfx::Rect(0, 0, 200, 200));

  auto* group_view = host_view()->AddChildView(std::make_unique<views::View>());
  auto* group_layout_manager = group_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()),
          *layout_manager_delegate(), *layout_manager_controller(),
          animation_coordinator(), animation_axis()));

  auto* nested_view = group_view->AddChildView(std::make_unique<views::View>());
  nested_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()),
          *layout_manager_delegate(), *layout_manager_controller(),
          animation_coordinator(), animation_axis()));
  auto* nested_tab = nested_view->AddChildView(std::make_unique<views::View>());
  nested_tab->SetPreferredSize(gfx::Size(40, 40));

  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_NE(group_layout_manager->target_layout().GetLayoutFor(nested_view),
            nullptr);

  std::unique_ptr<views::View> removed_nested =
      group_view->RemoveChildViewT(nested_view);
  EXPECT_EQ(
      group_layout_manager->target_layout().GetLayoutFor(removed_nested.get()),
      nullptr);

  removed_nested.reset();
  host_view()->InvalidateLayout();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
}

// Reparenting a view through two nested animating containers in the same layout
// turn (without an intermediate layout pass) while the intermediate container
// shifts and the inner container merges previous bounds starts the child at its
// original position and animates monotonically without parabolic overshoot.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       DoubleReparentIntoMergedNestedContainerHasNoOvershoot) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  const bool is_vertical =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical;

  widget()->SetBounds(gfx::Rect(0, 0, 300, 300));

  auto* leading_tab =
      host_view()->AddChildView(std::make_unique<views::View>());
  leading_tab->SetPreferredSize(gfx::Size(100, 100));

  auto* group_view = host_view()->AddChildView(std::make_unique<views::View>());
  auto* group_layout_manager = group_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()),
          *layout_manager_delegate(), *layout_manager_controller(),
          animation_coordinator(), animation_axis()));
  auto* header = group_view->AddChildView(std::make_unique<views::View>());
  header->SetPreferredSize(gfx::Size(20, 20));
  auto* grouped_tab = group_view->AddChildView(std::make_unique<views::View>());
  grouped_tab->SetPreferredSize(gfx::Size(40, 40));

  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  const gfx::Rect initial_leading_screen = leading_tab->GetBoundsInScreen();
  const gfx::Rect initial_grouped_screen = grouped_tab->GetBoundsInScreen();
  ASSERT_EQ(is_vertical ? leading_tab->bounds().y() : leading_tab->bounds().x(),
            0);
  ASSERT_EQ(is_vertical ? group_view->bounds().y() : group_view->bounds().x(),
            100);

  // Step 1: Move `leading_tab` from `host_view()` into `group_view`.
  group_layout_manager->AnimateAndReparentView(
      host_view()->RemoveChildViewT(leading_tab), initial_leading_screen);

  // Step 2: Without running layout, create `split_view` inside `group_view` and
  // move both `leading_tab` and `grouped_tab` into it.
  auto* split_view = group_view->AddChildView(std::make_unique<views::View>());
  auto* split_layout_manager = split_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(
              animation_axis(), animation_axis() ==
                                        TabCollectionAnimatingLayoutManager::
                                            AnimationAxis::kHorizontal
                                    ? std::optional<int>(100)
                                    : std::nullopt),
          *layout_manager_delegate(), *layout_manager_controller(),
          animation_coordinator(), animation_axis()));

  const gfx::Rect leading_screen_after_first_move =
      leading_tab->GetBoundsInScreen();
  EXPECT_EQ(leading_screen_after_first_move, initial_leading_screen);
  TabCollectionAnimatingLayoutManager::MergeAnimationStartBounds(
      split_view, leading_screen_after_first_move);
  split_layout_manager->AnimateAndReparentView(
      group_view->RemoveChildViewT(leading_tab),
      leading_screen_after_first_move);

  TabCollectionAnimatingLayoutManager::MergeAnimationStartBounds(
      split_view, initial_grouped_screen);
  split_layout_manager->AnimateAndReparentView(
      group_view->RemoveChildViewT(grouped_tab), initial_grouped_screen);

  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();

  EXPECT_EQ(leading_tab->GetBoundsInScreen(), initial_leading_screen);
  EXPECT_EQ(grouped_tab->GetBoundsInScreen(), initial_grouped_screen);

  auto pos_in_host = [&](views::View* view) {
    const gfx::Rect rect = views::View::ConvertRectToTarget(
        view, host_view(), view->GetLocalBounds());
    return is_vertical ? rect.y() : rect.x();
  };

  int prev_leading_pos = pos_in_host(leading_tab);
  EXPECT_EQ(prev_leading_pos, 0);
  int step = 0;
  while (layout_manager()->is_animating() ||
         group_layout_manager->is_animating() ||
         split_layout_manager->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(5));
    widget()->LayoutRootViewIfNecessary();

    const int curr_leading_pos = pos_in_host(leading_tab);
    EXPECT_GE(curr_leading_pos, prev_leading_pos) << "at step " << step;
    EXPECT_LE(curr_leading_pos, 20) << "at step " << step;
    prev_leading_pos = curr_leading_pos;
    ++step;
  }

  EXPECT_GT(step, 20);
  EXPECT_EQ(prev_leading_pos, 20);
}

// `MergeAnimationStartBounds()` is a no-op when `view` is detached (no
// animating parent or widget), while layout is suppressed, or while `view` is
// dragging, so stale start bounds are never left behind.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       MergeAnimationStartBoundsIgnoredWhenSuppressedDraggingOrDetached) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  const bool is_vertical =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical;

  widget()->SetBounds(gfx::Rect(0, 0, 200, 200));
  auto* anchor = host_view()->AddChildView(std::make_unique<views::View>());
  anchor->SetPreferredSize(gfx::Size(40, 40));
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  const gfx::Rect seed_screen = anchor->GetBoundsInScreen();
  ASSERT_FALSE(seed_screen.IsEmpty());

  // 1. Detached view (no animating parent or widget).
  auto detached = std::make_unique<views::View>();
  detached->SetPreferredSize(gfx::Size(40, 40));
  TabCollectionAnimatingLayoutManager::MergeAnimationStartBounds(detached.get(),
                                                                 seed_screen);
  views::View* attached = host_view()->AddChildView(std::move(detached));
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(is_vertical ? attached->height() : attached->width(), 0);
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  // 2. Layout suppressed.
  ON_CALL(*layout_manager_controller(), ShouldSuppressLayout)
      .WillByDefault(testing::Return(true));
  auto* suppressed_child =
      host_view()->AddChildView(std::make_unique<views::View>());
  suppressed_child->SetPreferredSize(gfx::Size(40, 40));
  TabCollectionAnimatingLayoutManager::MergeAnimationStartBounds(
      suppressed_child, seed_screen);
  ON_CALL(*layout_manager_controller(), ShouldSuppressLayout)
      .WillByDefault(testing::Return(false));
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(
      is_vertical ? suppressed_child->height() : suppressed_child->width(), 0);
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  // 3. View dragging.
  auto* dragged_child =
      host_view()->AddChildView(std::make_unique<views::View>());
  dragged_child->SetPreferredSize(gfx::Size(40, 40));
  ON_CALL(*layout_manager_controller(), IsViewDragging)
      .WillByDefault([dragged_child](const views::View& view) {
        return &view == dragged_child;
      });
  TabCollectionAnimatingLayoutManager::MergeAnimationStartBounds(dragged_child,
                                                                 seed_screen);
  ON_CALL(*layout_manager_controller(), IsViewDragging)
      .WillByDefault(testing::Return(false));
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  EXPECT_EQ(is_vertical ? dragged_child->height() : dragged_child->width(), 0);
}

// `MergeAnimationStartBounds()` restores full opacity on a newly added view
// whose `OnViewAdded()` initialized its layout animation layer to 0, because
// views with explicit start bounds do not fade in during `InterpolateLayout()`.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       MergeAnimationStartBoundsRestoresOpacityOnNewlyAddedView) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  ON_CALL(*layout_manager_delegate(), ShouldAnimateOpacityForAddAndRemove)
      .WillByDefault(testing::Return(true));

  widget()->SetBounds(gfx::Rect(0, 0, 200, 200));
  widget()->LayoutRootViewIfNecessary();

  auto* added_child =
      host_view()->AddChildView(std::make_unique<views::View>());
  added_child->SetPreferredSize(gfx::Size(40, 40));
  ASSERT_NE(added_child->layer(), nullptr);
  EXPECT_EQ(added_child->layer()->opacity(), 0.0f);

  gfx::Rect seed_screen(60, 60, 40, 40);
  views::View::ConvertRectToScreen(host_view(), &seed_screen);
  TabCollectionAnimatingLayoutManager::MergeAnimationStartBounds(added_child,
                                                                 seed_screen);
  EXPECT_EQ(added_child->layer()->opacity(), 1.0f);

  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Milliseconds(20));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_NE(added_child->layer(), nullptr);
  EXPECT_EQ(added_child->layer()->opacity(), 1.0f);
}

// `AnimateAndAddViewFromBounds` animates a newly added view from an explicit
// zero-width edge rect (e.g. a new side-by-side vertical split tab) rather than
// falling back to the host's default empty-bounds animation or fading opacity
// from zero.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       AnimateAndAddViewFromZeroWidthEdgeBounds) {
  if (animation_axis() !=
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical) {
    GTEST_SKIP();
  }
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  ON_CALL(*layout_manager_delegate(), ShouldAnimateOpacityForAddAndRemove)
      .WillByDefault(testing::Return(true));

  widget()->SetBounds(gfx::Rect(0, 0, 200, 200));
  auto* existing_child =
      host_view()->AddChildView(std::make_unique<views::View>());
  existing_child->SetPreferredSize(gfx::Size(200, 30));
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  const gfx::Rect existing_screen = existing_child->GetBoundsInScreen();
  const gfx::Rect edge_bounds_in_screen(existing_screen.right(),
                                        existing_screen.y(), 0,
                                        existing_screen.height());
  auto new_child_owned = std::make_unique<views::View>();
  views::View* const new_child = new_child_owned.get();
  new_child->SetPreferredSize(gfx::Size(200, 30));
  layout_manager()->AnimateAndAddViewFromBounds(std::move(new_child_owned),
                                                edge_bounds_in_screen);
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());

  // At t=0 the view starts at the zero-width edge rect with full height and
  // full opacity (not height=0 or opacity=0).
  EXPECT_EQ(new_child->bounds(), gfx::Rect(200, 0, 0, 30));
  ASSERT_NE(new_child->layer(), nullptr);
  EXPECT_FLOAT_EQ(new_child->layer()->opacity(), 1.0f);

  // Mid-animation it expands horizontally while keeping full height.
  task_environment()->FastForwardBy(base::Milliseconds(50));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_GT(new_child->width(), 0);
  EXPECT_LT(new_child->width(), 200);
  EXPECT_EQ(new_child->height(), 30);

  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_FALSE(layout_manager()->is_animating());
  EXPECT_EQ(new_child->bounds(), gfx::Rect(0, 30, 200, 30));
}

// Nested containers with an established cross-axis size animate cross-axis
// changes when their parent is animating (e.g. reflowing inside a pinned grid),
// snap when a top-level cross-axis resize snaps their parent, and snap when
// transitioning from a zero cross-axis size (empty install or detached attach).
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       NestedCrossAxisAnimationPolicy) {
  if (animation_axis() != TabCollectionAnimatingLayoutManager::AnimationAxis::
                              kHorizontalWrappingVertically) {
    GTEST_SKIP();
  }
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  SetLayoutManager(std::make_unique<TabCollectionAnimatingLayoutManager>(
      std::make_unique<EqualWidthGridLayoutManager>(),
      *layout_manager_delegate(), *layout_manager_controller(),
      animation_coordinator(),
      TabCollectionAnimatingLayoutManager::AnimationAxis::
          kHorizontalWrappingVertically));
  widget()->SetBounds(gfx::Rect(0, 0, 200, 100));

  auto* nested_view =
      host_view()->AddChildView(std::make_unique<views::View>());
  auto* nested_lm = nested_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(
              TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical),
          *layout_manager_delegate(), *layout_manager_controller(),
          animation_coordinator(),
          TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical));
  auto* tab0 = nested_view->AddChildView(std::make_unique<views::View>());

  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_EQ(tab0->width(), 200);

  // Case 1: Adding a sibling reflows `nested_view`'s width (200 -> 100) while
  // the parent animates with unchanged cross-axis width. `nested_view` animates
  // smoothly along its cross-axis.
  host_view()->AddChildView(std::make_unique<views::View>());
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());
  EXPECT_TRUE(nested_lm->is_animating());

  task_environment()->FastForwardBy(base::Milliseconds(50));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_GT(tab0->width(), 100);
  EXPECT_LT(tab0->width(), 200);

  // Case 2: A top-level cross-axis resize (200 -> 300) snaps the parent and
  // cascades the snap to `nested_view`.
  widget()->SetBounds(gfx::Rect(0, 0, 300, 100));
  widget()->LayoutRootViewIfNecessary();
  EXPECT_FALSE(layout_manager()->is_animating());
  EXPECT_FALSE(nested_lm->is_animating());
  EXPECT_EQ(tab0->width(), 150);

  // Case 3: A nested container populated while detached (zero cross-axis size)
  // snaps on attach even though the parent starts animating.
  auto detached_nested = std::make_unique<views::View>();
  auto* detached_lm = detached_nested->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(
              TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical),
          *layout_manager_delegate(), *layout_manager_controller(),
          animation_coordinator(),
          TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical));
  auto* detached_tab =
      detached_nested->AddChildView(std::make_unique<views::View>());
  ASSERT_EQ(detached_lm->target_layout().host_size.width(), 0);

  host_view()->AddChildView(std::move(detached_nested));
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());
  EXPECT_FALSE(detached_lm->is_animating());
  EXPECT_EQ(detached_tab->width(), 100);

  // Case 4: Installing a layout manager on an empty nested container while its
  // parent is animating snaps its initial host size rather than starting an
  // empty animation.
  auto* empty_nested =
      host_view()->AddChildView(std::make_unique<views::View>());
  auto* empty_lm = empty_nested->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(
              TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical),
          *layout_manager_delegate(), *layout_manager_controller(),
          animation_coordinator(),
          TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical));
  EXPECT_FALSE(empty_lm->is_animating());
  EXPECT_EQ(empty_lm->target_layout().host_size.width(), 75);

  // Case 5: A newly attached nested container whose unattached layout already
  // had a non-zero cross-axis padding width (e.g. `TabGroupViewVerticalLayout`
  // in a collapsed vertical tab strip or with pre-populated tabs) still snaps
  // on initial attach rather than animating its children's widths from zero.
  auto padded_nested = std::make_unique<views::View>();
  auto* padded_tab =
      padded_nested->AddChildView(std::make_unique<views::View>());
  auto* padded_lm = padded_nested->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<PaddedVerticalLayoutManager>(),
          *layout_manager_delegate(), *layout_manager_controller(),
          animation_coordinator(),
          TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical));
  ASSERT_EQ(padded_lm->target_layout().host_size.width(), 12);
  ASSERT_EQ(padded_lm->target_layout().GetLayoutFor(padded_tab)->bounds.width(),
            0);

  host_view()->AddChildView(std::move(padded_nested));
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(layout_manager()->is_animating());
  EXPECT_FALSE(padded_lm->is_animating());
  // 5 children in 300px grid => 60px each; child width = 60 - 12 = 48.
  EXPECT_EQ(padded_tab->width(), 48);
}

// A nested animating container (such as a SplitTabView attached to another
// window during a drag) immediately snaps its children to target bounds when it
// or an animating ancestor is marked as dragging, even if its target layout did
// not change after dragging started.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       DraggedNestedContainerSnapsToTargetLayout) {
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);

  widget()->SetBounds(gfx::Rect(0, 0, 200, 200));

  auto* group_view = host_view()->AddChildView(std::make_unique<views::View>());
  auto* group_layout_manager = group_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(animation_axis()),
          *layout_manager_delegate(), *layout_manager_controller(),
          animation_coordinator(), animation_axis()));

  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();

  auto create_animating_split = [&]() {
    auto* split_view =
        group_view->AddChildView(std::make_unique<views::View>());
    auto* split_lm = split_view->SetLayoutManager(
        std::make_unique<TabCollectionAnimatingLayoutManager>(
            std::make_unique<TestLayoutManager>(
                animation_axis(), animation_axis() ==
                                          TabCollectionAnimatingLayoutManager::
                                              AnimationAxis::kHorizontal
                                      ? std::optional<int>(100)
                                      : std::nullopt),
            *layout_manager_delegate(), *layout_manager_controller(),
            animation_coordinator(), animation_axis()));
    auto* tab0 = split_view->AddChildView(std::make_unique<views::View>());
    auto* tab1 = split_view->AddChildView(std::make_unique<views::View>());
    tab0->SetPreferredSize(gfx::Size(40, 40));
    tab1->SetPreferredSize(gfx::Size(40, 40));
    host_view()->InvalidateLayout();
    return std::tuple{split_view, split_lm, tab0, tab1};
  };

  const views::View* dragged_view = nullptr;
  ON_CALL(*layout_manager_controller(), IsViewDragging)
      .WillByDefault([&dragged_view](const views::View& view) {
        return &view == dragged_view;
      });

  // Case 1: The nested split container itself is dragged after starting an
  // animation from an empty starting layout (as in cross-window drag attach).
  {
    auto [split_view, split_lm, tab0, tab1] = create_animating_split();
    ASSERT_TRUE(split_lm->is_animating());

    const gfx::Rect target_tab0 =
        split_lm->target_layout().GetLayoutFor(tab0)->bounds;
    const gfx::Rect target_tab1 =
        split_lm->target_layout().GetLayoutFor(tab1)->bounds;
    ASSERT_FALSE(target_tab0.IsEmpty());
    ASSERT_FALSE(target_tab1.IsEmpty());

    dragged_view = split_view;
    widget()->LayoutRootViewIfNecessary();

    EXPECT_FALSE(split_lm->is_animating());
    EXPECT_EQ(tab0->bounds(), target_tab0);
    EXPECT_EQ(tab1->bounds(), target_tab1);

    dragged_view = nullptr;
    std::unique_ptr<views::View> removed_split =
        group_view->RemoveChildViewT(split_view);
    EXPECT_EQ(
        group_layout_manager->target_layout().GetLayoutFor(removed_split.get()),
        nullptr);
    removed_split.reset();
    host_view()->InvalidateLayout();
    task_environment()->FastForwardBy(base::Seconds(1));
    widget()->LayoutRootViewIfNecessary();
  }

  // Case 2: An animating ancestor (the group) is dragged while the nested
  // split container is animating.
  {
    auto [split_view, split_lm, tab0, tab1] = create_animating_split();
    ASSERT_TRUE(split_lm->is_animating());
    ASSERT_TRUE(group_layout_manager->is_animating());

    const gfx::Rect target_tab0 =
        split_lm->target_layout().GetLayoutFor(tab0)->bounds;
    const gfx::Rect target_tab1 =
        split_lm->target_layout().GetLayoutFor(tab1)->bounds;

    dragged_view = group_view;
    widget()->LayoutRootViewIfNecessary();

    EXPECT_FALSE(group_layout_manager->is_animating());
    EXPECT_FALSE(split_lm->is_animating());
    EXPECT_EQ(tab0->bounds(), target_tab0);
    EXPECT_EQ(tab1->bounds(), target_tab1);
    dragged_view = nullptr;
  }

  ON_CALL(*layout_manager_controller(), IsViewDragging)
      .WillByDefault(testing::Return(false));
}

// When a reparented `kStartToEnd` child is immediately destroyed in the same
// layout turn (e.g. closing the right tab of a split), its animate-out target
// tracks its preceding surviving sibling's target bounds rather than flying out
// to its old `start_bounds.right()`.
TEST_P(TabCollectionAnimatingLayoutManagerTest,
       ReparentedClosingStartToEndChildTracksPrecedingSiblingTarget) {
  if (!std::get<0>(GetParam())) {
    GTEST_SKIP();
  }
  gfx::ScopedAnimationDurationScaleMode normal_duration_mode(
      gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  const bool is_horizontal =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal;
  const bool is_vertical =
      animation_axis() ==
      TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical;
  widget()->SetBounds(gfx::Rect(0, 0, is_vertical ? 200 : 500, 100));

  auto* container = host_view()->AddChildView(std::make_unique<views::View>());
  auto model_layout =
      std::make_unique<ModelChildrenLayoutManager>(animation_axis());
  auto* raw_model_layout = model_layout.get();
  auto* container_lm = container->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::move(model_layout), *layout_manager_delegate(),
          *layout_manager_controller(), animation_coordinator(),
          animation_axis()));

  // Build a nested side-by-side container (`split_view`) with two children,
  // `left_tab` (0..100) and `right_tab` (100..200).
  auto* split_view = container->AddChildView(std::make_unique<views::View>());
  split_view->SetLayoutManager(
      std::make_unique<TabCollectionAnimatingLayoutManager>(
          std::make_unique<TestLayoutManager>(
              TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal),
          *layout_manager_delegate(), *layout_manager_controller(),
          animation_coordinator(),
          TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal));
  auto* left_tab = split_view->AddChildView(std::make_unique<views::View>());
  auto* right_tab = split_view->AddChildView(std::make_unique<views::View>());
  left_tab->SetPreferredSize(gfx::Size(100, 100));
  right_tab->SetPreferredSize(gfx::Size(100, 100));
  raw_model_layout->SetModelChildren({split_view});
  host_view()->InvalidateLayout();
  widget()->LayoutRootViewIfNecessary();
  task_environment()->FastForwardBy(base::Seconds(1));
  widget()->LayoutRootViewIfNecessary();
  ASSERT_FALSE(container_lm->is_animating());

  // Unsplit both children into `container`, shrink `left_tab`'s target width
  // to 140 (narrower than the 200px split for horizontal/wrapping axes), and
  // immediately close `right_tab`.
  const gfx::Rect left_screen = left_tab->GetBoundsInScreen();
  const gfx::Rect right_screen = right_tab->GetBoundsInScreen();
  ASSERT_EQ(left_tab->bounds(), gfx::Rect(0, 0, 100, 100));
  ASSERT_EQ(right_tab->bounds(), gfx::Rect(100, 0, 100, 100));

  left_tab->SetPreferredSize(gfx::Size(140, 100));
  raw_model_layout->SetModelChildren({left_tab});
  container_lm->AnimateAndReparentView(split_view->RemoveChildViewT(left_tab),
                                       left_screen);
  auto detached_right = split_view->RemoveChildViewT(right_tab);
  auto source_layout_info =
      std::make_unique<TabCollectionAnimatingLayoutManager::SourceLayoutInfo>();
  source_layout_info->animation_axis =
      TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal;
  source_layout_info->animation_direction =
      TabCollectionAnimatingLayoutManager::AnimationDirection::kStartToEnd;
  source_layout_info->anchor_view.SetView(left_tab);
  TabCollectionAnimatingLayoutManager::SetSourceLayoutInfo(
      detached_right.get(), std::move(source_layout_info));
  container_lm->AnimateAndReparentView(std::move(detached_right), right_screen);
  container_lm->AnimateAndDestroyChildView(split_view);
  container_lm->AnimateAndDestroyChildView(right_tab);
  widget()->LayoutRootViewIfNecessary();
  ASSERT_TRUE(container_lm->is_animating());

  const gfx::Rect left_target =
      container_lm->target_layout().GetLayoutFor(left_tab)->bounds;
  const int expected_overlap =
      is_horizontal ? std::min(TabStyle::Get()->GetTabOverlap(),
                               std::min(100, left_target.width()))
                    : 0;
  const int expected_target_x = left_target.right() - expected_overlap;

  int max_right_tab_x = right_tab->bounds().x();
  while (container_lm->is_animating()) {
    task_environment()->FastForwardBy(base::Milliseconds(10));
    widget()->LayoutRootViewIfNecessary();
    if (!container_lm->is_animating()) {
      break;
    }
    max_right_tab_x = std::max(max_right_tab_x, right_tab->bounds().x());
    EXPECT_LE(right_tab->bounds().x(), expected_target_x + 1);
  }
  EXPECT_LE(max_right_tab_x, expected_target_x + 1);
  raw_model_layout->SetModelChildren({});
}

INSTANTIATE_TEST_SUITE_P(
    All,
    TabCollectionAnimatingLayoutManagerTest,
    testing::Combine(
        testing::Bool(),
        testing::Values(
            TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical,
            TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal,
            TabCollectionAnimatingLayoutManager::AnimationAxis::
                kHorizontalWrappingVertically)),
    [](const testing::TestParamInfo<
        TabCollectionAnimatingLayoutManagerTest::ParamType>& info) {
      const bool duration_enabled = std::get<0>(info.param);
      const auto axis = std::get<1>(info.param);
      std::string axis_str;
      switch (axis) {
        case TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical:
          axis_str = "Vertical";
          break;
        case TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal:
          axis_str = "Horizontal";
          break;
        case TabCollectionAnimatingLayoutManager::AnimationAxis::
            kHorizontalWrappingVertically:
          axis_str = "HorizontalWrappingVertically";
          break;
      }
      return base::StrCat({
          duration_enabled ? "AnimationDurationEnabled"
                           : "AnimationDurationDisabled",
          "_",
          axis_str,
      });
    });
