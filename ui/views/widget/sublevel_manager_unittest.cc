// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/sublevel_manager.h"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

#include "build/buildflag.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/test/widget_test.h"

#if defined(USE_AURA)
#include <vector>

#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "ui/aura/window.h"
#include "ui/aura/window_observer.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/any_widget_observer.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

namespace views {

enum WidgetShowType { kShowActive, kShowInactive };

class SublevelManagerTest : public ViewsTestBase,
                            public testing::WithParamInterface<
                                std::tuple<ViewsTestBase::NativeWidgetType,
                                           WidgetShowType,
                                           Widget::InitParams::Activatable>> {
 public:
  SublevelManagerTest() = default;

  void SetUp() override {
    set_native_widget_type(
        std::get<ViewsTestBase::NativeWidgetType>(GetParam()));
    ViewsTestBase::SetUp();
  }

  std::unique_ptr<Widget> CreateChildWidget(
      Widget* parent,
      ui::ZOrderLevel level,
      int sublevel,
      Widget::InitParams::Activatable activatable) {
    Widget::InitParams params = CreateParamsForTestWidget();
    params.z_order = level;
    params.sublevel = sublevel;
    params.activatable = activatable;
    params.parent = parent->GetNativeView();
    return CreateTestWidget(std::move(params));
  }

  // Call Show() or ShowInactive() depending on WidgetShowType.
  void ShowWidget(const std::unique_ptr<Widget>& widget) {
    WidgetShowType show_type = std::get<WidgetShowType>(GetParam());
    if (show_type == WidgetShowType::kShowActive) {
      widget->Show();
    } else {
      widget->ShowInactive();
    }
    test::WidgetVisibleWaiter(widget.get()).Wait();
  }

  bool IsTrackingChildWidget(SublevelManager* manager, Widget* child) {
    return manager->IsTrackingChildWidget(child);
  }

  static std::string PrintTestName(
      const ::testing::TestParamInfo<SublevelManagerTest::ParamType>& info) {
    std::string test_name;
    switch (std::get<ViewsTestBase::NativeWidgetType>(info.param)) {
      case ViewsTestBase::NativeWidgetType::kDefault:
        test_name += "DefaultWidget";
        break;
      case ViewsTestBase::NativeWidgetType::kDesktop:
        test_name += "DesktopWidget";
        break;
    }
    test_name += "_";
    switch (std::get<WidgetShowType>(info.param)) {
      case WidgetShowType::kShowActive:
        test_name += "ShowActive";
        break;
      case WidgetShowType::kShowInactive:
        test_name += "ShowInactive";
        break;
    }
    test_name += "_";
    switch (std::get<Widget::InitParams::Activatable>(info.param)) {
      case Widget::InitParams::Activatable::kNo:
        test_name += "NotActivatable";
        break;
      case Widget::InitParams::Activatable::kYes:
        test_name += "Activatable";
        break;
      default:
        NOTREACHED();
    }
    return test_name;
  }
};

// Widgets should be stacked according to their sublevel regardless
// the order of showing.
TEST_P(SublevelManagerTest, EnsureSublevel) {
  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::array<std::unique_ptr<Widget>, 3> children;

  for (int sublevel = 0; sublevel < 3; sublevel++) {
    children[sublevel] = CreateChildWidget(
        root.get(), ui::ZOrderLevel::kNormal, sublevel,
        std::get<Widget::InitParams::Activatable>(GetParam()));
  }

  ShowWidget(root);

  auto order = std::to_array<size_t>({0, 1, 2});
  do {
    for (size_t i : order) {
      ShowWidget(children[i]);
    }
    for (size_t i = 0; i < order.size(); i++) {
      for (size_t j = 0; j < order.size(); j++) {
        if (i < j) {
          EXPECT_FALSE(test::WidgetTest::IsWindowStackedAbove(
              children[i].get(), children[j].get()));
        } else if (i > j) {
          EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(
              children[i].get(), children[j].get()));
        }
      }
    }
  } while (std::next_permutation(order.begin(), order.end()));
}

// Level should takes precedence over sublevel.
// TODO(crbug.com/40237029): disabled because currently non-desktop widgets
// ignore z-order level (except on ash) and we don't have a reliable way to
// test desktop widgets.
TEST_P(SublevelManagerTest, DISABLED_LevelSupersedeSublevel) {
  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::unique_ptr<Widget> low_level_widget, high_level_widget;

  // `high_level_widget` should be above `low_level_widget` that has a lower
  // level and a higher sublevel.
  low_level_widget =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 1,
                        std::get<Widget::InitParams::Activatable>(GetParam()));

  high_level_widget =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kFloatingWindow, 0,
                        std::get<Widget::InitParams::Activatable>(GetParam()));

  ShowWidget(root);
  ShowWidget(high_level_widget);
  ShowWidget(low_level_widget);

  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(high_level_widget.get(),
                                                     low_level_widget.get()));
}

// Widgets are re-ordered only within the same level.
TEST_P(SublevelManagerTest, SublevelOnlyEnsuredWithinSameLevel) {
  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::unique_ptr<Widget> low_level_widget1, low_level_widget2,
      high_level_widget;

  low_level_widget1 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 1,
                        std::get<Widget::InitParams::Activatable>(GetParam()));
  low_level_widget2 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 2,
                        std::get<Widget::InitParams::Activatable>(GetParam()));

  high_level_widget =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kFloatingWindow, 0,
                        std::get<Widget::InitParams::Activatable>(GetParam()));

  ShowWidget(root);
  ShowWidget(low_level_widget2);
  ShowWidget(low_level_widget1);
  ShowWidget(high_level_widget);

  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(high_level_widget.get(),
                                                     low_level_widget1.get()));
  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(high_level_widget.get(),
                                                     low_level_widget2.get()));
  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(low_level_widget2.get(),
                                                     low_level_widget1.get()));
}

// SetSublevel() should trigger re-ordering.
TEST_P(SublevelManagerTest, SetSublevel) {
  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::unique_ptr<Widget> child1, child2;

  child1 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 1,
                        std::get<Widget::InitParams::Activatable>(GetParam()));

  child2 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 2,
                        std::get<Widget::InitParams::Activatable>(GetParam()));

  ShowWidget(root);
  ShowWidget(child2);
  ShowWidget(child1);
  EXPECT_TRUE(
      test::WidgetTest::IsWindowStackedAbove(child2.get(), child1.get()));

  child1->SetZOrderSublevel(3);
  EXPECT_TRUE(
      test::WidgetTest::IsWindowStackedAbove(child1.get(), child2.get()));
}

TEST_P(SublevelManagerTest, GetSublevel) {
  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::unique_ptr<Widget> child1, child2;

  child1 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 1,
                        std::get<Widget::InitParams::Activatable>(GetParam()));

  child2 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 2,
                        std::get<Widget::InitParams::Activatable>(GetParam()));

  EXPECT_EQ(child1->GetZOrderSublevel(), 1);
  EXPECT_EQ(child2->GetZOrderSublevel(), 2);
}

// The stacking order between non-sibling widgets depend on the sublevels
// of the children of their most recent common ancestor.
TEST_P(SublevelManagerTest, GrandChildren) {
  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::array<std::unique_ptr<Widget>, 2> children;
  std::array<std::array<std::unique_ptr<Widget>, 2>, 2> grand_children;

  static_assert(children.size() == grand_children.size());

  for (size_t i = 0; i < children.size(); i++) {
    children[i] = CreateChildWidget(
        root.get(), ui::ZOrderLevel::kNormal, i,
        std::get<Widget::InitParams::Activatable>(GetParam()));
    for (size_t j = 0; j < grand_children[i].size(); j++) {
      grand_children[i][j] = CreateChildWidget(
          children[i].get(), ui::ZOrderLevel::kNormal, j,
          std::get<Widget::InitParams::Activatable>(GetParam()));
    }
  }

  ShowWidget(root);
  ShowWidget(children[1]);
  ShowWidget(children[0]);
  ShowWidget(grand_children[1][0]);
  ShowWidget(grand_children[0][1]);

  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(children[1].get(),
                                                     children[0].get()));

  // Even though grand_children[0][1] is shown later, because its parent has a
  // lower sublevel than grand_children[1][0]'s parent, it should be behind.
  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(
      grand_children[1][0].get(), grand_children[0][1].get()));
}

// The sublevel manager should be able to handle the Widget re-parenting.
TEST_P(SublevelManagerTest, WidgetReparent) {
  std::unique_ptr<Widget> root1 =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::unique_ptr<Widget> root2 =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::unique_ptr<Widget> child;

  child =
      CreateChildWidget(root1.get(), ui::ZOrderLevel::kNormal, 1,
                        std::get<Widget::InitParams::Activatable>(GetParam()));

  ShowWidget(root1);
  ShowWidget(child);

  ShowWidget(root2);
  Widget::ReparentNativeView(child->GetNativeView(), root2->GetNativeView());
  ShowWidget(child);

#if !BUILDFLAG(IS_MAC)
  // Mac does not allow re-parenting child widgets to nullptr.
  Widget::ReparentNativeView(child->GetNativeView(), nullptr);
  ShowWidget(child);
#endif
}

// Invisible widgets should be skipped to work around MacOS where
// stacking above them is no-op (crbug.com/1369180).
// When they become invisible, sublevels should be respected.
// TODO(crbug.com/587864485): Chronically flaky on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_SkipInvisibleWidget DISABLED_SkipInvisibleWidget
#else
#define MAYBE_SkipInvisibleWidget SkipInvisibleWidget
#endif
TEST_P(SublevelManagerTest, MAYBE_SkipInvisibleWidget) {
  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::array<std::unique_ptr<Widget>, 3> children;

  ShowWidget(root);
  for (size_t i = 0; i < children.size(); i++) {
    children[i] = CreateChildWidget(
        root.get(), ui::ZOrderLevel::kNormal, i,
        std::get<Widget::InitParams::Activatable>(GetParam()));
    ShowWidget(children[i]);

    // Hide the second widget.
    if (i == 1) {
      children[i]->Hide();
    }
  }

  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(children[2].get(),
                                                     children[0].get()));

  ShowWidget(children[1]);
  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(children[1].get(),
                                                     children[0].get()));
  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(children[2].get(),
                                                     children[1].get()));
}

// EnsureOwnerTreeSublevel() should preserve the relative order of widgets with
// the same sublevel.
TEST_P(SublevelManagerTest, EnsureOwnerTreeSublevelStability) {
  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::array<std::unique_ptr<Widget>, 3> children;

  // Create 3 children with the same sublevel.
  for (int i = 0; i < 3; i++) {
    children[i] = CreateChildWidget(
        root.get(), ui::ZOrderLevel::kNormal, 0,
        std::get<Widget::InitParams::Activatable>(GetParam()));
  }

  ShowWidget(root);

  // Show them in order 0, 1, 2.
  // They should be stacked 0 < 1 < 2.
  for (int i = 0; i < 3; i++) {
    ShowWidget(children[i]);
  }

  // Verify initial order.
  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(children[1].get(),
                                                     children[0].get()));
  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(children[2].get(),
                                                     children[1].get()));

  // Trigger EnsureOwnerTreeSublevel.
  root->GetSublevelManager()->EnsureOwnerTreeSublevel();

  // Verify order is preserved.
  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(children[1].get(),
                                                     children[0].get()));
  EXPECT_TRUE(test::WidgetTest::IsWindowStackedAbove(children[2].get(),
                                                     children[1].get()));
}

TEST_P(SublevelManagerTest, DestroyingChildIsUntracked) {
  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::unique_ptr<Widget> child =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 0,
                        std::get<Widget::InitParams::Activatable>(GetParam()));
  Widget* child_ptr = child.get();

  ASSERT_TRUE(IsTrackingChildWidget(root->GetSublevelManager(), child_ptr));

  child.reset();

  EXPECT_FALSE(IsTrackingChildWidget(root->GetSublevelManager(), child_ptr));
}

#if defined(USE_AURA)
namespace {

class OnStackingChangedCallbackObserver : public aura::WindowObserver {
 public:
  OnStackingChangedCallbackObserver(aura::Window* window,
                                    base::OnceClosure callback)
      : callback_(std::move(callback)) {
    observation_.Observe(window);
  }

  void OnWindowStackingChanged(aura::Window* window) override {
    if (callback_) {
      observation_.Reset();
      std::move(callback_).Run();
    }
  }

  void OnWindowDestroying(aura::Window* window) override {
    observation_.Reset();
  }

 private:
  base::ScopedObservation<aura::Window, aura::WindowObserver> observation_{
      this};
  base::OnceClosure callback_;
};

class OnOcclusionChangedCallbackObserver : public aura::WindowObserver {
 public:
  OnOcclusionChangedCallbackObserver(aura::Window* window,
                                     base::OnceClosure callback)
      : callback_(std::move(callback)) {
    observation_.Observe(window);
  }

  void OnWindowOcclusionChanged(aura::Window* window) override {
    if (callback_) {
      observation_.Reset();
      std::move(callback_).Run();
    }
  }

  void OnWindowDestroying(aura::Window* window) override {
    observation_.Reset();
  }

 private:
  base::ScopedObservation<aura::Window, aura::WindowObserver> observation_{
      this};
  base::OnceClosure callback_;
};

void MakeOpaqueAtBounds(Widget* widget, const gfx::Rect& bounds) {
  widget->SetBounds(bounds);
  widget->GetNativeWindow()->SetTransparent(false);
}

}  // namespace

// Regression test for crbug.com/590077497: adding child widgets synchronously
// during `StackAboveWidget()` reallocates `SublevelManager::children_` and must
// not invalidate iterators in `OrderChildWidget()`.
TEST_P(SublevelManagerTest, ReentrantChildAddedDuringOrderChildWidget) {
  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  ShowWidget(root);

  const auto activatable =
      std::get<Widget::InitParams::Activatable>(GetParam());
  std::unique_ptr<Widget> child0 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 0, activatable);
  std::unique_ptr<Widget> child1 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 1, activatable);
  std::unique_ptr<Widget> child2 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 2, activatable);

  ShowWidget(child0);
  ShowWidget(child2);

  // Exercise the `prev_widget` path: ordering `child1` (sublevel 1) stacks it
  // above `child0` (sublevel 0). Synchronously add enough children during
  // stacking to force `children_` reallocation.
  std::vector<std::unique_ptr<Widget>> extra_children;
  bool prev_callback_ran = false;
  OnStackingChangedCallbackObserver prev_observer(
      child1->GetNativeWindow(), base::BindLambdaForTesting([&]() {
        prev_callback_ran = true;
        for (int i = 0; i < 16; ++i) {
          extra_children.push_back(CreateChildWidget(
              root.get(), ui::ZOrderLevel::kNormal, 3, activatable));
        }
      }));

  ShowWidget(child1);
  EXPECT_TRUE(prev_callback_ran);
  EXPECT_TRUE(IsTrackingChildWidget(root->GetSublevelManager(), child1.get()));
  EXPECT_TRUE(
      test::WidgetTest::IsWindowStackedAbove(child1.get(), child0.get()));

  // Exercise the `next_widget` path: moving `child2` to sublevel -1 has no
  // preceding visible sibling, so it stacks relative to `child0`.
  bool next_callback_ran = false;
  OnStackingChangedCallbackObserver next_observer(
      child2->GetNativeWindow(), base::BindLambdaForTesting([&]() {
        next_callback_ran = true;
        for (int i = 0; i < 32; ++i) {
          extra_children.push_back(CreateChildWidget(
              root.get(), ui::ZOrderLevel::kNormal, 4, activatable));
        }
      }));

  child2->SetZOrderSublevel(-1);
  EXPECT_TRUE(next_callback_ran);
  EXPECT_TRUE(IsTrackingChildWidget(root->GetSublevelManager(), child2.get()));
  EXPECT_TRUE(
      test::WidgetTest::IsWindowStackedAbove(child0.get(), child2.get()));
}

// Destroying the child being ordered during `StackAboveWidget()` (via
// occlusion notification) must not re-insert a dangling pointer into
// `SublevelManager::children_` or UAF in `Widget::HandleShowRequested()`.
TEST_P(SublevelManagerTest, ReentrantChildDestroyedDuringOrderChildWidget) {
  const gfx::Rect kOverlapBounds(0, 0, 100, 100);
  const gfx::Rect kNonOverlapBounds(200, 0, 100, 100);
  const auto activatable =
      std::get<Widget::InitParams::Activatable>(GetParam());

  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  MakeOpaqueAtBounds(root.get(), kNonOverlapBounds);
  ShowWidget(root);

  std::unique_ptr<Widget> child0 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 0, activatable);
  MakeOpaqueAtBounds(child0.get(), kOverlapBounds);
  ShowWidget(child0);

  // `occluded` sits at sublevel 1 (above `child0`), so it is initially visible.
  std::unique_ptr<Widget> occluded =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 1, activatable);
  MakeOpaqueAtBounds(occluded.get(), kOverlapBounds);
  ShowWidget(occluded);
  occluded->GetNativeWindow()->TrackOcclusionState();
  ASSERT_EQ(occluded->GetNativeWindow()->GetOcclusionState(),
            aura::Window::OcclusionState::VISIBLE);

  Widget* child0_ptr = child0.get();
  bool callback_ran = false;
  OnOcclusionChangedCallbackObserver observer(occluded->GetNativeWindow(),
                                              base::BindLambdaForTesting([&]() {
                                                callback_ran = true;
                                                child0.reset();
                                              }));

  // Raising `child0` to sublevel 2 stacks it above `occluded`, synchronously
  // firing `OnWindowOcclusionChanged` inside `OrderChildWidget()`, which
  // destroys `child0`.
  child0->SetZOrderSublevel(2);

  EXPECT_TRUE(callback_ran);
  EXPECT_EQ(child0, nullptr);
  EXPECT_FALSE(IsTrackingChildWidget(root->GetSublevelManager(), child0_ptr));
}

// Verifies that `Widget::HandleShowRequested()` defers occlusion notifications
// until after `EnsureOwnerSublevel()` and `OnAnyWidgetShown()` complete.
TEST_P(SublevelManagerTest, ReentrantChildDestroyedDuringShowInactive) {
  const gfx::Rect kOverlapBounds(0, 0, 100, 100);
  const gfx::Rect kNonOverlapBounds(200, 0, 100, 100);
  const auto activatable =
      std::get<Widget::InitParams::Activatable>(GetParam());

  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  MakeOpaqueAtBounds(root.get(), kNonOverlapBounds);
  ShowWidget(root);

  std::unique_ptr<Widget> occluded =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 1, activatable);
  MakeOpaqueAtBounds(occluded.get(), kOverlapBounds);
  ShowWidget(occluded);
  occluded->GetNativeWindow()->TrackOcclusionState();

  std::unique_ptr<Widget> child =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 2, activatable);
  MakeOpaqueAtBounds(child.get(), kOverlapBounds);
  // Ensure `child` starts below `occluded` in native stacking order regardless
  // of platform activation-time reordering (e.g., Windows).
  occluded->StackAboveWidget(child.get());
  ASSERT_EQ(occluded->GetNativeWindow()->GetOcclusionState(),
            aura::Window::OcclusionState::VISIBLE);

  // Calling `ShowInactive()` invokes `HandleShowRequested()` ->
  // `EnsureOwnerSublevel()` -> `OrderChildWidget()`, stacking `child` above
  // `occluded`. Occlusion notifications must be deferred until after
  // `OnAnyWidgetShown()` completes.
  Widget* child_ptr = child.get();
  bool shown_callback_ran = false;
  bool occlusion_callback_ran = false;
  AnyWidgetObserver any_widget_observer{test::AnyWidgetTestPasskey()};
  any_widget_observer.set_shown_callback(
      base::BindLambdaForTesting([&](Widget* widget) {
        if (widget == child_ptr) {
          EXPECT_FALSE(occlusion_callback_ran);
          shown_callback_ran = true;
        }
      }));
  OnOcclusionChangedCallbackObserver observer(occluded->GetNativeWindow(),
                                              base::BindLambdaForTesting([&]() {
                                                EXPECT_TRUE(shown_callback_ran);
                                                occlusion_callback_ran = true;
                                                child.reset();
                                              }));

  child->ShowInactive();

  EXPECT_TRUE(shown_callback_ran);
  EXPECT_TRUE(occlusion_callback_ran);
  EXPECT_EQ(child, nullptr);
  EXPECT_FALSE(IsTrackingChildWidget(root->GetSublevelManager(), child_ptr));
}

// Verifies that occlusion computation is paused across the two-step
// `next_widget` stacking workaround (`child` above `next_widget`, then
// `next_widget` above `child`), so the transient inverted stacking state does
// not dispatch spurious occlusion notifications mid-operation.
TEST_P(SublevelManagerTest, OcclusionDeferredAcrossTwoStepNextWidgetStacking) {
  const gfx::Rect kOverlapBounds(0, 0, 100, 100);
  const gfx::Rect kNonOverlapBounds(200, 0, 100, 100);
  const auto activatable =
      std::get<Widget::InitParams::Activatable>(GetParam());

  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  MakeOpaqueAtBounds(root.get(), kNonOverlapBounds);
  ShowWidget(root);

  std::unique_ptr<Widget> child0 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 0, activatable);
  MakeOpaqueAtBounds(child0.get(), kOverlapBounds);

  std::unique_ptr<Widget> occluded =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 1, activatable);
  MakeOpaqueAtBounds(occluded.get(), kOverlapBounds);
  ShowWidget(occluded);
  occluded->GetNativeWindow()->TrackOcclusionState();
  ASSERT_EQ(occluded->GetNativeWindow()->GetOcclusionState(),
            aura::Window::OcclusionState::VISIBLE);

  // `child0` (sublevel 0) has no preceding sibling, so `OrderChildWidget()`
  // temporarily stacks `child0` above `occluded` and then stacks `occluded`
  // back above `child0`. With occlusion paused across `EnsureOwnerSublevel()`,
  // `occluded` remains VISIBLE throughout and never notifies observers. Use
  // `ShowInactive()` so activation does not stack `child0` to top beforehand.
  bool occlusion_callback_ran = false;
  OnOcclusionChangedCallbackObserver observer(
      occluded->GetNativeWindow(),
      base::BindLambdaForTesting([&]() { occlusion_callback_ran = true; }));

  child0->ShowInactive();

  EXPECT_FALSE(occlusion_callback_ran);
  EXPECT_EQ(occluded->GetNativeWindow()->GetOcclusionState(),
            aura::Window::OcclusionState::VISIBLE);
  EXPECT_TRUE(
      test::WidgetTest::IsWindowStackedAbove(occluded.get(), child0.get()));
}

// Destroying an ancestor widget during `EnsureOwnerSublevel()` must not UAF
// when continuing the walk up the widget hierarchy.
TEST_P(SublevelManagerTest, ReentrantParentDestroyedDuringEnsureOwnerSublevel) {
  const gfx::Rect kOverlapBounds(0, 0, 100, 100);
  const gfx::Rect kNonOverlapBounds(200, 0, 100, 100);
  const auto activatable =
      std::get<Widget::InitParams::Activatable>(GetParam());

  std::unique_ptr<Widget> grandparent =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  MakeOpaqueAtBounds(grandparent.get(), kNonOverlapBounds);
  ShowWidget(grandparent);

  std::unique_ptr<Widget> parent = CreateChildWidget(
      grandparent.get(), ui::ZOrderLevel::kNormal, 0, activatable);
  MakeOpaqueAtBounds(parent.get(), kOverlapBounds);
  ShowWidget(parent);

  std::unique_ptr<Widget> occluded = CreateChildWidget(
      grandparent.get(), ui::ZOrderLevel::kNormal, 1, activatable);
  MakeOpaqueAtBounds(occluded.get(), kOverlapBounds);
  ShowWidget(occluded);
  occluded->GetNativeWindow()->TrackOcclusionState();
  ASSERT_EQ(occluded->GetNativeWindow()->GetOcclusionState(),
            aura::Window::OcclusionState::VISIBLE);

  std::unique_ptr<Widget> child =
      CreateChildWidget(parent.get(), ui::ZOrderLevel::kNormal, 0, activatable);
  MakeOpaqueAtBounds(child.get(), kNonOverlapBounds);
  ShowWidget(child);

  bool callback_ran = false;
  OnOcclusionChangedCallbackObserver observer(occluded->GetNativeWindow(),
                                              base::BindLambdaForTesting([&]() {
                                                callback_ran = true;
                                                child.reset();
                                                parent.reset();
                                              }));

  // Raising `parent` above `occluded` stacks it above `occluded`, triggering
  // `OnWindowOcclusionChanged` which destroys `parent` (and `child`) during
  // `EnsureOwnerSublevel()`.
  parent->SetZOrderSublevel(2);

  EXPECT_TRUE(callback_ran);
  EXPECT_EQ(parent, nullptr);
  EXPECT_EQ(child, nullptr);
}

// Destroying sibling widgets during `EnsureOwnerTreeSublevel()` must not UAF
// when continuing iteration over remaining children.
TEST_P(SublevelManagerTest,
       ReentrantSiblingDestroyedDuringEnsureOwnerTreeSublevel) {
  const gfx::Rect kOverlapBounds(0, 0, 100, 100);
  const gfx::Rect kNonOverlapBounds(200, 0, 100, 100);
  const auto activatable =
      std::get<Widget::InitParams::Activatable>(GetParam());

  std::unique_ptr<Widget> root =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  MakeOpaqueAtBounds(root.get(), kNonOverlapBounds);
  ShowWidget(root);

  std::unique_ptr<Widget> occluded =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 1, activatable);
  MakeOpaqueAtBounds(occluded.get(), kOverlapBounds);
  ShowWidget(occluded);
  occluded->GetNativeWindow()->TrackOcclusionState();

  // Create `child0` (sublevel 2) and `child1` (sublevel 0) after showing
  // `occluded` so platform activation-time reordering (e.g., Windows) does not
  // pre-reorder them. Place `child0` below `occluded` in native order while
  // leaving `children_` out of order (`[occluded(1), child0(2), child1(0)]`).
  std::unique_ptr<Widget> child0 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 2, activatable);
  MakeOpaqueAtBounds(child0.get(), kOverlapBounds);
  occluded->StackAboveWidget(child0.get());
  child0->GetNativeWindow()->Show();
  ASSERT_EQ(occluded->GetNativeWindow()->GetOcclusionState(),
            aura::Window::OcclusionState::VISIBLE);

  std::unique_ptr<Widget> child1 =
      CreateChildWidget(root.get(), ui::ZOrderLevel::kNormal, 0, activatable);
  MakeOpaqueAtBounds(child1.get(), kNonOverlapBounds);

  Widget* child0_ptr = child0.get();
  Widget* child1_ptr = child1.get();
  bool callback_ran = false;
  OnOcclusionChangedCallbackObserver observer(occluded->GetNativeWindow(),
                                              base::BindLambdaForTesting([&]() {
                                                callback_ran = true;
                                                child1.reset();
                                                child0.reset();
                                              }));

  root->GetSublevelManager()->EnsureOwnerTreeSublevel();

  EXPECT_TRUE(callback_ran);
  EXPECT_EQ(child0, nullptr);
  EXPECT_EQ(child1, nullptr);
  EXPECT_FALSE(IsTrackingChildWidget(root->GetSublevelManager(), child0_ptr));
  EXPECT_FALSE(IsTrackingChildWidget(root->GetSublevelManager(), child1_ptr));
}
#endif  // defined(USE_AURA)

// TODO(crbug.com/40227915): We should also test NativeWidgetType::kDesktop,
// but currently IsWindowStackedAbove() does not work for desktop widgets.
INSTANTIATE_TEST_SUITE_P(
    ,
    SublevelManagerTest,
    ::testing::Combine(
        ::testing::Values(ViewsTestBase::NativeWidgetType::kDefault),
        ::testing::Values(WidgetShowType::kShowActive,
                          WidgetShowType::kShowInactive),
        ::testing::Values(Widget::InitParams::Activatable::kNo,
                          Widget::InitParams::Activatable::kYes)),
    SublevelManagerTest::PrintTestName);

}  // namespace views
