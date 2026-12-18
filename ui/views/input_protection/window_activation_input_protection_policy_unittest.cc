// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/input_protection/window_activation_input_protection_policy.h"

#include <memory>
#include <utility>

#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/test/mock_input_event_activation_protector.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/widget.h"

namespace views::test {

namespace {

class TestBubbleDialogDelegate : public BubbleDialogDelegate {
 public:
  explicit TestBubbleDialogDelegate(View* anchor_view)
      : BubbleDialogDelegate(anchor_view) {
    set_close_on_deactivate(false);
  }
};

class UnparentedTestBubbleDialogDelegate : public TestBubbleDialogDelegate {
 public:
  UnparentedTestBubbleDialogDelegate(View* anchor_view,
                                     gfx::NativeWindow context)
      : TestBubbleDialogDelegate(anchor_view), context_(context) {
    set_has_parent(false);
  }

  // BubbleDialogDelegate:
  void OnBeforeBubbleWidgetInit(Widget::InitParams* params,
                                Widget* widget) const override {
    params->context = context_;
  }

 private:
  const gfx::NativeWindow context_;
};

}  // namespace

class WindowActivationInputProtectionPolicyTest : public WidgetTest {
 public:
  WindowActivationInputProtectionPolicyTest()
      : WidgetTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    scoped_feature_list_.InitAndEnableFeature(features::kEnableInputProtection);
  }

  void FastForwardBy(base::TimeDelta delta) {
    task_environment()->FastForwardBy(delta);
  }

 protected:
  std::unique_ptr<Widget> CreateWidgetWithZOrder(
      ui::ZOrderLevel z_order = ui::ZOrderLevel::kNormal) {
    Widget::InitParams params = CreateParams(Widget::InitParams::TYPE_WINDOW);
    params.z_order = z_order;
    params.ownership = Widget::InitParams::CLIENT_OWNS_WIDGET;
    auto widget = std::make_unique<Widget>();
    widget->Init(std::move(params));
    return widget;
  }

  ui::MouseEvent CreateMouseEvent(const gfx::Point& screen_point,
                                  View* target_view) {
    gfx::Point local_point = screen_point;
    View::ConvertPointFromScreen(target_view, &local_point);
    return ui::MouseEvent(ui::EventType::kMousePressed, local_point,
                          local_point, ui::EventTimeForNow(), 0, 0);
  }

  // Shows the widget, waits for it to become visible, and synchronously
  // activates it.
  void ShowAndActivateWidget(Widget& widget) {
    widget.Show();
    WidgetVisibleWaiter(&widget).Wait();
    ActivateWidget(widget);
  }

  // Activates an already-shown widget synchronously across platforms. On Aura
  // `WidgetTest`s, `SimulateNativeActivate()` only updates `TestFocusClient`
  // and does not notify `wm::DefaultActivationClient` or
  // `OnNativeWidgetActivationChanged()`.
  void ActivateWidget(Widget& widget) {
#if !BUILDFLAG(IS_MAC)
    widget.Activate();
#else
    SimulateNativeActivate(&widget);
#endif
  }

  // Deactivates the given widget. On Mac, this creates and returns a temporary
  // helper widget to steal focus. To keep the target widget deactivated, the
  // caller must keep the returned widget alive.
  [[nodiscard]] std::unique_ptr<Widget> DeactivateWidget(Widget* widget) {
#if !BUILDFLAG(IS_MAC)
    widget->Deactivate();
    return nullptr;
#else
    // macOS does not support `Widget::Deactivate()`. To force the widget to
    // lose activation, we must explicitly activate another widget to steal
    // focus.
    auto focus_stealer = CreateWidgetWithZOrder();
    ShowAndActivateWidget(*focus_stealer);
    return focus_stealer;
#endif
  }

  struct BubblePolicyFixture {
    // Declared in reverse destruction order so `policy` and `child_widget` are
    // destroyed before `bubble_delegate` and `parent_widget`.
    std::unique_ptr<Widget> parent_widget;
    std::unique_ptr<TestBubbleDialogDelegate> bubble_delegate;
    std::unique_ptr<Widget> child_widget;
    std::unique_ptr<WindowActivationInputProtectionPolicy> policy;
  };

  BubblePolicyFixture CreateBubbleWithOnAnyActivationPolicy(
      bool has_parent = true) {
    BubblePolicyFixture fixture;
    fixture.parent_widget = CreateWidgetWithZOrder();
    fixture.parent_widget->SetBounds(gfx::Rect(0, 0, 400, 400));
    ShowAndActivateWidget(*fixture.parent_widget);

    if (has_parent) {
      fixture.bubble_delegate = std::make_unique<TestBubbleDialogDelegate>(
          fixture.parent_widget->GetContentsView());
    } else {
      fixture.bubble_delegate =
          std::make_unique<UnparentedTestBubbleDialogDelegate>(
              fixture.parent_widget->GetContentsView(), GetContext());
    }
    fixture.child_widget =
        BubbleDialogDelegate::CreateBubble(fixture.bubble_delegate.get());
    ShowAndActivateWidget(*fixture.child_widget);

    fixture.policy = std::make_unique<WindowActivationInputProtectionPolicy>(
        fixture.child_widget.get(), WindowActivationInputProtectionPolicy::
                                        ActivationTrigger::kOnAnyActivation);
    return fixture;
  }

  bool IsClickBlocked(WindowActivationInputProtectionPolicy& policy,
                      Widget& widget,
                      const InputEventActivationProtector& protector) {
    const gfx::Point center =
        widget.GetNonDecoratedClientAreaBoundsInScreen().CenterPoint();
    ui::MouseEvent click = CreateMouseEvent(center, widget.GetRootView());
    return policy.IsPossiblyUnintendedInteraction(click, widget.GetRootView(),
                                                  protector);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

#if BUILDFLAG(IS_FUCHSIA) && defined(ARCH_CPU_ARM64) && !defined(NDEBUG)
// TODO(crbug.com/464455929): Crash in llvm on Fuchsia arm64 in debug.
#define MAYBE_ParentInvisibleOnActivation_TriggersProtection \
  DISABLED_ParentInvisibleOnActivation_TriggersProtection
#else
#define MAYBE_ParentInvisibleOnActivation_TriggersProtection \
  ParentInvisibleOnActivation_TriggersProtection
#endif
TEST_F(WindowActivationInputProtectionPolicyTest,
       MAYBE_ParentInvisibleOnActivation_TriggersProtection) {
  // Create parent widget.
  auto parent_widget = CreateWidgetWithZOrder();
  parent_widget->SetBounds(gfx::Rect(0, 0, 400, 400));
  ShowAndActivateWidget(*parent_widget);

  // Create child widget (bubble) anchored to parent.
  auto bubble_delegate = std::make_unique<TestBubbleDialogDelegate>(
      parent_widget->GetContentsView());
  std::unique_ptr<Widget> child_widget =
      BubbleDialogDelegate::CreateBubble(bubble_delegate.get());

  // Construct policy for child.
  auto policy = std::make_unique<WindowActivationInputProtectionPolicy>(
      child_widget.get());

  MockInputEventActivationProtector mock_protector;

  // Show child.
  ShowAndActivateWidget(*child_widget);

  // Since we just showed the child widget and the parent was visible, the
  // interaction should not be blocked.
  gfx::Point child_center =
      child_widget->GetNonDecoratedClientAreaBoundsInScreen().CenterPoint();
  ui::MouseEvent initial_click_allowed =
      CreateMouseEvent(child_center, child_widget->GetRootView());
  EXPECT_FALSE(policy->IsPossiblyUnintendedInteraction(
      initial_click_allowed, child_widget->GetRootView(), mock_protector));

  // Hide parent.
  parent_widget->Hide();
  auto focus_stealer = DeactivateWidget(child_widget.get());
  WidgetVisibleWaiter(parent_widget.get()).WaitUntilInvisible();

  // Fast forward past the cooldown.
  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  // Now show parent and activate child.
  ShowAndActivateWidget(*parent_widget);
  ShowAndActivateWidget(*child_widget);

  // Click immediately. It should be blocked because parent was previously
  // invisible, so activation reset the protection cooldown.
  ui::MouseEvent click_after_restore_blocked =
      CreateMouseEvent(child_center, child_widget->GetRootView());
  EXPECT_TRUE(policy->IsPossiblyUnintendedInteraction(
      click_after_restore_blocked, child_widget->GetRootView(),
      mock_protector));

  // Fast forward past cooldown again.
  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  // Click should be allowed.
  ui::MouseEvent click_after_cooldown_allowed =
      CreateMouseEvent(child_center, child_widget->GetRootView());
  EXPECT_FALSE(policy->IsPossiblyUnintendedInteraction(
      click_after_cooldown_allowed, child_widget->GetRootView(),
      mock_protector));
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       ChildHideThenShowWithParentVisible_DoesNotTriggerProtection) {
  // Create parent widget.
  auto parent_widget = CreateWidgetWithZOrder();
  parent_widget->SetBounds(gfx::Rect(0, 0, 400, 400));
  ShowAndActivateWidget(*parent_widget);

  // Create child widget (bubble) anchored to parent.
  auto bubble_delegate = std::make_unique<TestBubbleDialogDelegate>(
      parent_widget->GetContentsView());
  std::unique_ptr<Widget> child_widget =
      BubbleDialogDelegate::CreateBubble(bubble_delegate.get());

  // Construct policy for child.
  auto policy = std::make_unique<WindowActivationInputProtectionPolicy>(
      child_widget.get());

  MockInputEventActivationProtector mock_protector;

  // Show child.
  ShowAndActivateWidget(*child_widget);

  // Verify click is allowed immediately. Since the parent window was visible
  // when the child was shown, no activation cooldown is triggered.
  const gfx::Point child_center =
      child_widget->GetNonDecoratedClientAreaBoundsInScreen().CenterPoint();
  ui::MouseEvent initial_click_allowed =
      CreateMouseEvent(child_center, child_widget->GetRootView());
  EXPECT_FALSE(policy->IsPossiblyUnintendedInteraction(
      initial_click_allowed, child_widget->GetRootView(), mock_protector));

  // Explicitly hide child. Parent remains visible.
  child_widget->Hide();
  WidgetVisibleWaiter(child_widget.get()).WaitUntilInvisible();
  EXPECT_TRUE(parent_widget->IsVisible());

  // Show child again and activate.
  ShowAndActivateWidget(*child_widget);

  // Click immediately. It should not be blocked because parent was visible the
  // whole time, so activation should not reset the protection cooldown.
  ui::MouseEvent click_after_child_show_allowed =
      CreateMouseEvent(child_center, child_widget->GetRootView());
  EXPECT_FALSE(policy->IsPossiblyUnintendedInteraction(
      click_after_child_show_allowed, child_widget->GetRootView(),
      mock_protector));
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       ParentVisibleAtPolicyCreation_DoesNotTriggerProtection) {
  // Create parent widget.
  auto parent_widget = CreateWidgetWithZOrder();
  parent_widget->SetBounds(gfx::Rect(0, 0, 400, 400));
  ShowAndActivateWidget(*parent_widget);

  // Create child widget (bubble) anchored to parent.
  auto bubble_delegate = std::make_unique<TestBubbleDialogDelegate>(
      parent_widget->GetContentsView());
  std::unique_ptr<Widget> child_widget =
      BubbleDialogDelegate::CreateBubble(bubble_delegate.get());

  // Show child.
  ShowAndActivateWidget(*child_widget);

  // Now construct policy for child (after it is already visible).
  auto policy = std::make_unique<WindowActivationInputProtectionPolicy>(
      child_widget.get());

  // Activate child.
  ActivateWidget(*child_widget);

  // Click immediately. It should not be blocked because parent was visible when
  // the policy was created, so it should have initialized to visible and not
  // triggered protection on activation.
  const gfx::Point child_center =
      child_widget->GetNonDecoratedClientAreaBoundsInScreen().CenterPoint();
  MockInputEventActivationProtector mock_protector;
  ui::MouseEvent click_after_activation_allowed =
      CreateMouseEvent(child_center, child_widget->GetRootView());
  EXPECT_FALSE(policy->IsPossiblyUnintendedInteraction(
      click_after_activation_allowed, child_widget->GetRootView(),
      mock_protector));
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       ReactivationWithParentVisible_DoesNotTriggerProtection) {
  // Create parent widget.
  auto parent_widget = CreateWidgetWithZOrder();
  parent_widget->SetBounds(gfx::Rect(0, 0, 400, 400));
  ShowAndActivateWidget(*parent_widget);

  // Create child widget (bubble) anchored to parent.
  auto bubble_delegate = std::make_unique<TestBubbleDialogDelegate>(
      parent_widget->GetContentsView());
  std::unique_ptr<Widget> child_widget =
      BubbleDialogDelegate::CreateBubble(bubble_delegate.get());

  // Construct policy for child.
  auto policy = std::make_unique<WindowActivationInputProtectionPolicy>(
      child_widget.get());

  MockInputEventActivationProtector mock_protector;

  // Show child.
  ShowAndActivateWidget(*child_widget);

  // Verify click is allowed.
  const gfx::Point child_center =
      child_widget->GetNonDecoratedClientAreaBoundsInScreen().CenterPoint();
  ui::MouseEvent initial_click_allowed =
      CreateMouseEvent(child_center, child_widget->GetRootView());
  EXPECT_FALSE(policy->IsPossiblyUnintendedInteraction(
      initial_click_allowed, child_widget->GetRootView(), mock_protector));

  // Deactivate child (simulating popup taking focus). Parent remains visible.
  auto focus_stealer = DeactivateWidget(child_widget.get());
  EXPECT_TRUE(parent_widget->IsVisible());

  // Activate child again (simulating popup closing).
  ActivateWidget(*child_widget);

  // Click immediately. It should not be blocked because parent was visible.
  ui::MouseEvent click_after_reactivation_allowed =
      CreateMouseEvent(child_center, child_widget->GetRootView());
  EXPECT_FALSE(policy->IsPossiblyUnintendedInteraction(
      click_after_reactivation_allowed, child_widget->GetRootView(),
      mock_protector));
}

#if BUILDFLAG(IS_FUCHSIA) && defined(ARCH_CPU_ARM64) && !defined(NDEBUG)
// TODO(crbug.com/464455929): Crash in llvm on Fuchsia arm64 in debug.
#define MAYBE_ParentHideWhileChildInactive_TriggersProtection \
  DISABLED_ParentHideWhileChildInactive_TriggersProtection
#else
#define MAYBE_ParentHideWhileChildInactive_TriggersProtection \
  ParentHideWhileChildInactive_TriggersProtection
#endif
TEST_F(WindowActivationInputProtectionPolicyTest,
       MAYBE_ParentHideWhileChildInactive_TriggersProtection) {
  // Create parent widget.
  auto parent_widget = CreateWidgetWithZOrder();
  parent_widget->SetBounds(gfx::Rect(0, 0, 400, 400));
  ShowAndActivateWidget(*parent_widget);

  // Create child widget (bubble) anchored to parent.
  auto bubble_delegate = std::make_unique<TestBubbleDialogDelegate>(
      parent_widget->GetContentsView());
  std::unique_ptr<Widget> child_widget =
      BubbleDialogDelegate::CreateBubble(bubble_delegate.get());

  auto policy = std::make_unique<WindowActivationInputProtectionPolicy>(
      child_widget.get());
  MockInputEventActivationProtector mock_protector;

  ShowAndActivateWidget(*child_widget);

  // Deactivate child first while parent remains visible.
  auto focus_stealer = DeactivateWidget(child_widget.get());
  EXPECT_TRUE(parent_widget->IsVisible());

  // Now hide the parent while the child is already inactive.
  parent_widget->Hide();
  WidgetVisibleWaiter(parent_widget.get()).WaitUntilInvisible();

  // Fast forward past cooldown.
  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  // Show parent and reactivate child.
  ShowAndActivateWidget(*parent_widget);
  ShowAndActivateWidget(*child_widget);

  // Click immediately. It should be blocked because the parent was hidden while
  // the child was inactive.
  const gfx::Point child_center =
      child_widget->GetNonDecoratedClientAreaBoundsInScreen().CenterPoint();
  ui::MouseEvent click_blocked =
      CreateMouseEvent(child_center, child_widget->GetRootView());
  EXPECT_TRUE(policy->IsPossiblyUnintendedInteraction(
      click_blocked, child_widget->GetRootView(), mock_protector));

  // Fast forward past cooldown again.
  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  // Click should now be allowed.
  ui::MouseEvent click_allowed =
      CreateMouseEvent(child_center, child_widget->GetRootView());
  EXPECT_FALSE(policy->IsPossiblyUnintendedInteraction(
      click_allowed, child_widget->GetRootView(), mock_protector));
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       OnAnyActivation_HostWidgetActivation_TriggersProtection) {
  auto fixture = CreateBubbleWithOnAnyActivationPolicy();
  MockInputEventActivationProtector mock_protector;

  EXPECT_FALSE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));

  // Deactivate the tree by activating an unrelated window while keeping the
  // parent visible, then reactivate the host widget.
  auto other_widget = CreateWidgetWithZOrder();
  ShowAndActivateWidget(*other_widget);
  EXPECT_TRUE(fixture.parent_widget->IsVisible());
  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  ActivateWidget(*fixture.parent_widget);

  EXPECT_TRUE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));

  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  EXPECT_FALSE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       OnAnyActivation_TargetWidgetActivation_TriggersProtection) {
  auto fixture = CreateBubbleWithOnAnyActivationPolicy();
  MockInputEventActivationProtector mock_protector;

  auto other_widget = CreateWidgetWithZOrder();
  ShowAndActivateWidget(*other_widget);
  EXPECT_TRUE(fixture.parent_widget->IsVisible());
  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  ActivateWidget(*fixture.child_widget);

  EXPECT_TRUE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));

  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  EXPECT_FALSE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       OnAnyActivation_UnrelatedSiblingActivation_DoesNotTrigger) {
  auto fixture = CreateBubbleWithOnAnyActivationPolicy();
  MockInputEventActivationProtector mock_protector;

  auto sibling_delegate = std::make_unique<TestBubbleDialogDelegate>(
      fixture.parent_widget->GetContentsView());
  std::unique_ptr<Widget> sibling_widget =
      BubbleDialogDelegate::CreateBubble(sibling_delegate.get());
  ShowAndActivateWidget(*sibling_widget);

  EXPECT_FALSE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       OnAnyActivation_ClosedWidget_IgnoresHostActivation) {
  auto fixture = CreateBubbleWithOnAnyActivationPolicy();
  MockInputEventActivationProtector mock_protector;

  auto other_widget = CreateWidgetWithZOrder();
  ShowAndActivateWidget(*other_widget);

  fixture.child_widget->Close();
  ActivateWidget(*fixture.parent_widget);

  ui::MouseEvent click(ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
                       ui::EventTimeForNow(), 0, 0);
  EXPECT_FALSE(fixture.policy->IsPossiblyUnintendedInteraction(click, nullptr,
                                                               mock_protector));
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       OnAnyActivation_HostWidgetDestroyed_ResetsObservationsCleanly) {
  auto fixture = CreateBubbleWithOnAnyActivationPolicy();

  fixture.parent_widget->CloseNow();
  fixture.parent_widget.reset();
  fixture.child_widget.reset();
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       OnAnyActivation_StandalonePrimaryWidget_TriggersProtection) {
  auto standalone_widget = CreateWidgetWithZOrder();
  standalone_widget->SetBounds(gfx::Rect(0, 0, 400, 400));
  ShowAndActivateWidget(*standalone_widget);

  auto policy = std::make_unique<WindowActivationInputProtectionPolicy>(
      standalone_widget.get(), WindowActivationInputProtectionPolicy::
                                   ActivationTrigger::kOnAnyActivation);
  MockInputEventActivationProtector mock_protector;

  auto other_widget = CreateWidgetWithZOrder();
  ShowAndActivateWidget(*other_widget);
  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  ActivateWidget(*standalone_widget);

  EXPECT_TRUE(IsClickBlocked(*policy, *standalone_widget, mock_protector));

  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  EXPECT_FALSE(IsClickBlocked(*policy, *standalone_widget, mock_protector));
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       OnAnyActivation_OnProtectionStopped_ClearsTimestamp) {
  auto fixture = CreateBubbleWithOnAnyActivationPolicy();
  MockInputEventActivationProtector mock_protector;

  auto other_widget = CreateWidgetWithZOrder();
  ShowAndActivateWidget(*other_widget);
  ActivateWidget(*fixture.parent_widget);

  EXPECT_TRUE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));

  fixture.policy->OnProtectionStopped();

  EXPECT_FALSE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));
}

TEST_F(WindowActivationInputProtectionPolicyTest,
       OnAnyActivation_UnparentedAnchoredBubble_TriggersProtection) {
  auto fixture = CreateBubbleWithOnAnyActivationPolicy(/*has_parent=*/false);
  ASSERT_EQ(fixture.child_widget->parent(), nullptr);
  ASSERT_EQ(fixture.child_widget->GetPrimaryWindowWidget(),
            fixture.parent_widget.get());
  MockInputEventActivationProtector mock_protector;

  // Activating the unparented bubble itself triggers protection even though its
  // primary window widget is not in its `Widget::parent()` chain.
  auto other_widget = CreateWidgetWithZOrder();
  ShowAndActivateWidget(*other_widget);
  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  ActivateWidget(*fixture.child_widget);

  EXPECT_TRUE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));

  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  // Activating the anchor's primary window widget also triggers protection.
  ActivateWidget(*other_widget);
  ActivateWidget(*fixture.parent_widget);

  EXPECT_TRUE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));

  FastForwardBy(mock_protector.cooldown_interval() + base::Milliseconds(1));

  EXPECT_FALSE(
      IsClickBlocked(*fixture.policy, *fixture.child_widget, mock_protector));
}

}  // namespace views::test
