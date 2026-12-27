// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/picture_in_picture/pip_child_dialog_observer_helper.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_animation_observer.h"
#include "ui/compositor/layer_animator.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace {

enum class AnimationTrigger {
  kUserBoundsChange,
  kFinishPendingChildResize,
};

class TestPipHelperDelegate : public PipChildDialogObserverHelper::Delegate {
 public:
  explicit TestPipHelperDelegate(views::Widget* pip_widget)
      : pip_widget_(pip_widget) {}

  views::Widget* GetPipWidget() override { return pip_widget_; }
  gfx::Size ComputeDialogPadding() const override { return gfx::Size(10, 10); }
  void EnforceTucking() override {
    if (on_enforce_tucking_) {
      std::move(on_enforce_tucking_).Run();
    }
  }
  void PositionChildDialog(views::Widget* child_dialog) override {
    if (on_position_child_dialog_) {
      on_position_child_dialog_.Run(child_dialog);
    }
  }
  void OnUserDesiredBoundsChanged(const gfx::Rect& bounds) override {
    last_user_desired_bounds_ = bounds;
  }

  void set_on_enforce_tucking(base::OnceClosure cb) {
    on_enforce_tucking_ = std::move(cb);
  }
  void set_on_position_child_dialog(
      base::RepeatingCallback<void(views::Widget*)> cb) {
    on_position_child_dialog_ = std::move(cb);
  }

  const gfx::Rect& last_user_desired_bounds() const {
    return last_user_desired_bounds_;
  }

 private:
  raw_ptr<views::Widget> pip_widget_;
  gfx::Rect last_user_desired_bounds_;
  base::OnceClosure on_enforce_tucking_;
  base::RepeatingCallback<void(views::Widget*)> on_position_child_dialog_;
};

class OneShotAnimationStartObserver : public ui::LayerAnimationObserver {
 public:
  explicit OneShotAnimationStartObserver(base::OnceClosure on_started)
      : on_started_(std::move(on_started)) {}

  void Observe(ui::LayerAnimator* animator) {
    observations_.AddObservation(animator);
  }

  // ui::LayerAnimationObserver:
  void OnLayerAnimationStarted(ui::LayerAnimationSequence* sequence) override {
    if (on_started_) {
      observations_.RemoveAllObservations();
      std::move(on_started_).Run();
    }
  }
  void OnLayerAnimationEnded(ui::LayerAnimationSequence* sequence) override {}
  void OnLayerAnimationAborted(ui::LayerAnimationSequence* sequence) override {}
  void OnLayerAnimationScheduled(
      ui::LayerAnimationSequence* sequence) override {}

 private:
  base::OnceClosure on_started_;
  base::ScopedMultiSourceObservation<ui::LayerAnimator,
                                     ui::LayerAnimationObserver>
      observations_{this};
};

}  // namespace

class PipChildDialogObserverHelperTest
    : public views::ViewsTestBase,
      public testing::WithParamInterface<AnimationTrigger> {
 public:
  void SetUp() override {
    views::ViewsTestBase::SetUp();

    pip_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    pip_widget_->SetBounds(gfx::Rect(100, 100, 200, 200));
    pip_widget_->Show();

    delegate_ = std::make_unique<TestPipHelperDelegate>(pip_widget_.get());
    helper_ = std::make_unique<PipChildDialogObserverHelper>(delegate_.get());
  }

  void TearDown() override {
    helper_.reset();
    delegate_.reset();
    pip_widget_.reset();
    dialog_delegates_.clear();
    views::ViewsTestBase::TearDown();
  }

 protected:
  std::unique_ptr<views::Widget> CreateModalChildDialog(const gfx::Size& size) {
    auto dialog_delegate = std::make_unique<views::WidgetDelegate>();
    dialog_delegate->SetModalType(ui::mojom::ModalType::kWindow);
    views::WidgetDelegate* raw_delegate = dialog_delegate.get();
    dialog_delegates_.push_back(std::move(dialog_delegate));

    auto params = CreateParams(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                               views::Widget::InitParams::TYPE_WINDOW);
    params.parent = pip_widget_->GetNativeView();
    params.delegate = raw_delegate;
    auto child = std::make_unique<views::Widget>();
    child->Init(std::move(params));
    child->SetBounds(gfx::Rect(gfx::Point(100, 100), size));
    child->Show();
    return child;
  }

  void TriggerWaitingDialogAnimations() {
    switch (GetParam()) {
      case AnimationTrigger::kUserBoundsChange:
        pip_widget_->SetBounds(gfx::Rect(100, 100, 220, 220));
        break;
      case AnimationTrigger::kFinishPendingChildResize:
        helper_->RunPendingChildResizeForTesting();
        break;
    }
  }

  gfx::Size ExpectedUserDesiredSize() const {
    return GetParam() == AnimationTrigger::kUserBoundsChange
               ? gfx::Size(220, 220)
               : gfx::Size(200, 200);
  }

  views::Widget* pip_widget() { return pip_widget_.get(); }
  TestPipHelperDelegate* delegate() { return delegate_.get(); }
  std::unique_ptr<PipChildDialogObserverHelper>& helper() { return helper_; }

 private:
  std::vector<std::unique_ptr<views::WidgetDelegate>> dialog_delegates_;
  std::unique_ptr<views::Widget> pip_widget_;
  std::unique_ptr<TestPipHelperDelegate> delegate_;
  std::unique_ptr<PipChildDialogObserverHelper> helper_;
};

// Regression test for crbug.com/590071832: opening another child dialog
// synchronously while `AnimateDialogsWaitingForResize()` starts a fade-in
// animation must not read from a reallocated `base::flat_set` buffer, drop the
// new dialog's resize, or clobber its resize state.
TEST_P(PipChildDialogObserverHelperTest,
       AnimateDialogsWaitingForResize_HandlesReentrantInsert) {
  auto child1 = CreateModalChildDialog(gfx::Size(50, 50));
  auto child2 = CreateModalChildDialog(gfx::Size(50, 50));

  // Enlarge both children via `OnWidgetBoundsChanged` so both wait in
  // `child_dialogs_waiting_for_resize_` at opacity 0 while the batch timer is
  // armed.
  child1->SetBounds(gfx::Rect(100, 100, 250, 200));
  child2->SetBounds(gfx::Rect(100, 100, 300, 200));
  ASSERT_EQ(0.0f, child1->GetLayer()->GetTargetOpacity());
  ASSERT_EQ(0.0f, child2->GetLayer()->GetTargetOpacity());

  std::unique_ptr<views::Widget> child3;
  OneShotAnimationStartObserver observer(base::BindLambdaForTesting(
      [&]() { child3 = CreateModalChildDialog(gfx::Size(380, 240)); }));
  observer.Observe(child1->GetLayer()->GetAnimator());
  observer.Observe(child2->GetLayer()->GetAnimator());

  TriggerWaitingDialogAnimations();

  ASSERT_TRUE(child3);
  EXPECT_EQ(1.0f, child1->GetLayer()->GetTargetOpacity());
  EXPECT_EQ(1.0f, child2->GetLayer()->GetTargetOpacity());
  EXPECT_EQ(1.0f, child3->GetLayer()->GetTargetOpacity());
  EXPECT_TRUE(child1->GetContentsView()->GetCanProcessEventsWithinSubtree());
  EXPECT_TRUE(child2->GetContentsView()->GetCanProcessEventsWithinSubtree());
  EXPECT_TRUE(child3->GetContentsView()->GetCanProcessEventsWithinSubtree());
  EXPECT_GE(pip_widget()->GetWindowBoundsInScreen().width(), 390);
  EXPECT_GE(pip_widget()->GetWindowBoundsInScreen().height(), 250);
  if (GetParam() == AnimationTrigger::kUserBoundsChange) {
    EXPECT_EQ(ExpectedUserDesiredSize(),
              delegate()->last_user_desired_bounds().size());
  }

  // Closing all child dialogs should revert to the user-desired bounds rather
  // than leaving the window stuck at `child3`'s enlarged bounds.
  child3.reset();
  child2.reset();
  child1.reset();
  EXPECT_EQ(ExpectedUserDesiredSize(),
            pip_widget()->GetWindowBoundsInScreen().size());
}

TEST_P(PipChildDialogObserverHelperTest,
       AnimateDialogsWaitingForResize_HandlesReentrantSiblingDestruction) {
  auto child1 = CreateModalChildDialog(gfx::Size(50, 50));
  auto child2 = CreateModalChildDialog(gfx::Size(50, 50));

  child1->SetBounds(gfx::Rect(100, 100, 250, 200));
  child2->SetBounds(gfx::Rect(100, 100, 300, 200));

  // Destroy whichever waiting dialog has not yet started its fade-in animation.
  OneShotAnimationStartObserver observer(base::BindLambdaForTesting([&]() {
    if (child1 && child1->GetLayer()->GetTargetOpacity() == 0.0f) {
      child1.reset();
    } else {
      child2.reset();
    }
  }));
  observer.Observe(child1->GetLayer()->GetAnimator());
  observer.Observe(child2->GetLayer()->GetAnimator());

  TriggerWaitingDialogAnimations();

  views::Widget* surviving = child1 ? child1.get() : child2.get();
  ASSERT_TRUE(surviving);
  EXPECT_EQ(1.0f, surviving->GetLayer()->GetTargetOpacity());
  EXPECT_TRUE(surviving->GetContentsView()->GetCanProcessEventsWithinSubtree());
}

TEST_P(PipChildDialogObserverHelperTest,
       AnimateDialogsWaitingForResize_HandlesReentrantCloseAllAndRequeue) {
  auto child1 = CreateModalChildDialog(gfx::Size(50, 50));
  child1->SetBounds(gfx::Rect(100, 100, 250, 200));

  std::unique_ptr<views::Widget> replacement;
  OneShotAnimationStartObserver observer(base::BindLambdaForTesting([&]() {
    child1.reset();
    replacement = CreateModalChildDialog(gfx::Size(50, 50));
    replacement->SetBounds(gfx::Rect(100, 100, 280, 210));
  }));
  observer.Observe(child1->GetLayer()->GetAnimator());

  TriggerWaitingDialogAnimations();

  ASSERT_TRUE(replacement);
  EXPECT_TRUE(helper()->IsChildResizePendingForTesting());
  helper()->RunPendingChildResizeForTesting();
  EXPECT_GE(pip_widget()->GetWindowBoundsInScreen().width(), 290);
  replacement.reset();
  EXPECT_EQ(ExpectedUserDesiredSize(),
            pip_widget()->GetWindowBoundsInScreen().size());
}

TEST_P(PipChildDialogObserverHelperTest,
       AnimateDialogsWaitingForResize_HandlesReentrantHelperDestruction) {
  auto child1 = CreateModalChildDialog(gfx::Size(50, 50));
  child1->SetBounds(gfx::Rect(100, 100, 250, 200));

  OneShotAnimationStartObserver observer(
      base::BindLambdaForTesting([&]() { helper().reset(); }));
  observer.Observe(child1->GetLayer()->GetAnimator());

  TriggerWaitingDialogAnimations();
  EXPECT_FALSE(helper());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PipChildDialogObserverHelperTest,
    testing::Values(AnimationTrigger::kUserBoundsChange,
                    AnimationTrigger::kFinishPendingChildResize));

class PipChildDialogObserverHelperFinishResizeTest
    : public PipChildDialogObserverHelperTest {};

TEST_F(PipChildDialogObserverHelperFinishResizeTest,
       HandlesReentrantSiblingDestructionDuringPosition) {
  auto child1 = CreateModalChildDialog(gfx::Size(50, 50));
  auto child2 = CreateModalChildDialog(gfx::Size(50, 50));

  child1->SetBounds(gfx::Rect(100, 100, 250, 200));
  child2->SetBounds(gfx::Rect(100, 100, 300, 200));

  bool destroyed = false;
  delegate()->set_on_position_child_dialog(
      base::BindLambdaForTesting([&](views::Widget* positioned_child) {
        if (destroyed) {
          return;
        }
        destroyed = true;
        if (positioned_child == child1.get()) {
          child2.reset();
        } else {
          child1.reset();
        }
      }));

  helper()->RunPendingChildResizeForTesting();

  views::Widget* surviving = child1 ? child1.get() : child2.get();
  ASSERT_TRUE(surviving);
  EXPECT_EQ(1.0f, surviving->GetLayer()->GetTargetOpacity());
  EXPECT_TRUE(surviving->GetContentsView()->GetCanProcessEventsWithinSubtree());
}

TEST_F(PipChildDialogObserverHelperFinishResizeTest,
       HandlesReentrantHelperDestructionInEnforceTucking) {
  auto child1 = CreateModalChildDialog(gfx::Size(50, 50));
  child1->SetBounds(gfx::Rect(100, 100, 250, 200));

  delegate()->set_on_enforce_tucking(
      base::BindLambdaForTesting([&]() { helper().reset(); }));

  helper()->RunPendingChildResizeForTesting();
  EXPECT_FALSE(helper());
}
