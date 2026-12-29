// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/wm/desks/desks_window_occlusion_calculator.h"

#include <memory>
#include <utility>

#include "ash/public/cpp/shell_window_ids.h"
#include "ash/shell.h"
#include "ash/style/icon_button.h"
#include "ash/test/ash_test_base.h"
#include "ash/wm/desks/desk.h"
#include "ash/wm/desks/desk_bar_view_base.h"
#include "ash/wm/desks/desk_mini_view.h"
#include "ash/wm/desks/desk_preview_view.h"
#include "ash/wm/desks/desks_controller.h"
#include "ash/wm/desks/desks_histogram_enums.h"
#include "ash/wm/desks/desks_test_api.h"
#include "ash/wm/desks/desks_test_util.h"
#include "ash/wm/desks/overview_desk_bar_view.h"
#include "ash/wm/overview/overview_controller.h"
#include "ash/wm/overview/overview_grid.h"
#include "ash/wm/overview/overview_test_util.h"
#include "ash/wm/window_state.h"
#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "chromeos/ui/base/app_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/aura/client/window_types.h"
#include "ui/aura/env.h"
#include "ui/aura/test/test_window_builder.h"
#include "ui/aura/test/test_window_delegate.h"
#include "ui/aura/window.h"
#include "ui/aura/window_observer.h"
#include "ui/aura/window_occlusion_tracker.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_tree_owner.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"

namespace ash {
namespace {

class DesksWindowOcclusionCalculatorTest : public AshTestBase {
 public:
  DesksWindowOcclusionCalculatorTest() = default;
  DesksWindowOcclusionCalculatorTest(
      const DesksWindowOcclusionCalculatorTest&) = delete;
  DesksWindowOcclusionCalculatorTest& operator=(
      const DesksWindowOcclusionCalculatorTest&) = delete;
  ~DesksWindowOcclusionCalculatorTest() override = default;

  void SetUp() override { AshTestBase::SetUp(); }

  void TearDown() override {
    calculator_.reset();
    AshTestBase::TearDown();
  }

  void CreateCalculator() {
    calculator_ = std::make_unique<DesksWindowOcclusionCalculator>();
  }

  aura::Window* GetActiveDeskContainer() {
    return DesksController::Get()->active_desk()->GetDeskContainerForRoot(
        Shell::GetPrimaryRootWindow());
  }

 protected:
  std::unique_ptr<DesksWindowOcclusionCalculator> calculator_;
};

class OcclusionChangedCallbackObserver : public aura::WindowObserver {
 public:
  OcclusionChangedCallbackObserver(aura::Window* window,
                                   base::OnceClosure callback)
      : callback_(std::move(callback)) {
    observation_.Observe(window);
  }
  OcclusionChangedCallbackObserver(const OcclusionChangedCallbackObserver&) =
      delete;
  OcclusionChangedCallbackObserver& operator=(
      const OcclusionChangedCallbackObserver&) = delete;
  ~OcclusionChangedCallbackObserver() override = default;

  // aura::WindowObserver:
  void OnWindowOcclusionChanged(aura::Window* window) override {
    if (callback_) {
      std::move(callback_).Run();
    }
  }

 private:
  base::OnceClosure callback_;
  base::ScopedObservation<aura::Window, aura::WindowObserver> observation_{
      this};
};

bool HasLayerWithName(const ui::Layer* layer, const std::string& name) {
  if (layer->name() == name) {
    return true;
  }
  for (ui::Layer* child : layer->children()) {
    if (HasLayerWithName(child, name)) {
      return true;
    }
  }
  return false;
}

// Creates a visible window that is not in a desk container, so that snapshots
// of desks do not lock its occlusion state.
std::unique_ptr<aura::Window> CreateTrackedWindowOutsideDesks() {
  std::unique_ptr<aura::Window> window =
      aura::test::TestWindowBuilder()
          .SetColorWindowDelegate(SK_ColorBLUE)
          .SetParent(Shell::GetContainer(Shell::GetPrimaryRootWindow(),
                                         kShellWindowId_AlwaysOnTopContainer))
          .SetBounds(gfx::Rect(10, 10, 100, 100))
          .SetWindowType(aura::client::WINDOW_TYPE_NORMAL)
          .AllowAllWindowStates()
          .Build();
  window->TrackOcclusionState();
  return window;
}

}  // namespace

TEST_F(DesksWindowOcclusionCalculatorTest, BasicOcclusionStateIsCorrect) {
  auto win0 =
      CreateWindowWithAppType(chromeos::AppType::NON_APP, {10, 10, 100, 100});
  auto win1 =
      CreateWindowWithAppType(chromeos::AppType::NON_APP, {10, 10, 100, 100});

  aura::Window* container = GetActiveDeskContainer();
  container->StackChildAtTop(win1.get());

  win0->TrackOcclusionState();
  win1->TrackOcclusionState();

  CreateCalculator();

  calculator_->SnapshotOcclusionStateForWindows({container});

  EXPECT_EQ(calculator_->GetOcclusionState(win1.get()),
            aura::Window::OcclusionState::VISIBLE);
  EXPECT_EQ(calculator_->GetOcclusionState(win0.get()),
            aura::Window::OcclusionState::OCCLUDED);
}

TEST_F(DesksWindowOcclusionCalculatorTest,
       SnapshotRemainsStaticAfterWindowMoved) {
  auto win0 =
      CreateWindowWithAppType(chromeos::AppType::NON_APP, {10, 10, 100, 100});
  auto win1 =
      CreateWindowWithAppType(chromeos::AppType::NON_APP, {10, 10, 100, 100});
  aura::Window* container = GetActiveDeskContainer();
  container->StackChildAtTop(win1.get());

  win0->TrackOcclusionState();
  win1->TrackOcclusionState();

  CreateCalculator();

  calculator_->SnapshotOcclusionStateForWindows({container});

  EXPECT_EQ(calculator_->GetOcclusionState(win1.get()),
            aura::Window::OcclusionState::VISIBLE);
  EXPECT_EQ(calculator_->GetOcclusionState(win0.get()),
            aura::Window::OcclusionState::OCCLUDED);

  // Move win1 so it no longer occludes win0.
  win1->SetBounds({120, 10, 100, 100});

  // The calculator should STILL return OCCLUDED for win0 because we haven't
  // taken a new snapshot.
  EXPECT_EQ(calculator_->GetOcclusionState(win0.get()),
            aura::Window::OcclusionState::OCCLUDED);

  // Force cache invalidation by notifying content changed.
  auto* desks_controller = DesksController::Get();
  desks_controller->desks()[desks_controller->GetActiveDeskIndex()]
      ->NotifyContentChanged();

  // Snapshot again.
  calculator_->SnapshotOcclusionStateForWindows({container});

  // Now win0 should be visible.
  EXPECT_EQ(calculator_->GetOcclusionState(win0.get()),
            aura::Window::OcclusionState::VISIBLE);
}

TEST_F(DesksWindowOcclusionCalculatorTest, SnapshotUpdatesAfterWindowDeleted) {
  auto win0 =
      CreateWindowWithAppType(chromeos::AppType::NON_APP, {10, 10, 100, 100});
  auto win1 =
      CreateWindowWithAppType(chromeos::AppType::NON_APP, {10, 10, 100, 100});
  aura::Window* container = GetActiveDeskContainer();
  container->StackChildAtTop(win1.get());

  win0->TrackOcclusionState();
  win1->TrackOcclusionState();

  CreateCalculator();

  calculator_->SnapshotOcclusionStateForWindows({container});

  EXPECT_EQ(calculator_->GetOcclusionState(win0.get()),
            aura::Window::OcclusionState::OCCLUDED);

  // Delete win1. This should trigger OnContentChanged and clear cache.
  win1.reset();

  // Snapshot again.
  calculator_->SnapshotOcclusionStateForWindows({container});

  // Now win0 should be visible.
  EXPECT_EQ(calculator_->GetOcclusionState(win0.get()),
            aura::Window::OcclusionState::VISIBLE);
}

TEST_F(DesksWindowOcclusionCalculatorTest,
       DoesNotMutateGlobalWindowOcclusionState) {
  auto win0 =
      CreateWindowWithAppType(chromeos::AppType::NON_APP, {10, 10, 100, 100});
  auto win1 =
      CreateWindowWithAppType(chromeos::AppType::NON_APP, {10, 10, 100, 100});
  aura::Window* container = GetActiveDeskContainer();
  container->StackChildAtTop(win1.get());

  win0->TrackOcclusionState();
  win1->TrackOcclusionState();

  // Initially, global tracker computes states.
  EXPECT_EQ(win1->GetOcclusionState(), aura::Window::OcclusionState::VISIBLE);
  EXPECT_EQ(win0->GetOcclusionState(), aura::Window::OcclusionState::OCCLUDED);

  // Create calculator (locks them to current states).
  CreateCalculator();

  // Now pause the global tracker to simulate overview.
  aura::WindowOcclusionTracker::ScopedPause pause;

  // Move win1 to unocclude win0.
  win1->SetBounds({120, 10, 100, 100});

  // Since global tracker is paused, the window properties should NOT update.
  EXPECT_EQ(win0->GetOcclusionState(), aura::Window::OcclusionState::OCCLUDED);

  // Take a snapshot.
  calculator_->SnapshotOcclusionStateForWindows({container});

  // The snapshot should compute the TRUE state (win0 is VISIBLE).
  EXPECT_EQ(calculator_->GetOcclusionState(win0.get()),
            aura::Window::OcclusionState::VISIBLE);

  // But the GLOBAL state of the window should STILL be OCCLUDED (unchanged).
  EXPECT_EQ(win0->GetOcclusionState(), aura::Window::OcclusionState::OCCLUDED);
}

// Regression test for crbug.com/597856329: an observer may delete the
// calculator, so it must not be notified while a snapshot is being taken.
TEST_F(DesksWindowOcclusionCalculatorTest, SnapshotDoesNotNotifyObservers) {
  std::unique_ptr<aura::Window> window = CreateTrackedWindowOutsideDesks();
  CreateCalculator();

  OcclusionChangedCallbackObserver observer(
      window.get(), base::BindLambdaForTesting([&]() { calculator_.reset(); }));
  {
    aura::WindowOcclusionTracker::ScopedPause pause;
    window->Hide();
    calculator_->SnapshotOcclusionStateForWindows({GetActiveDeskContainer()});
    EXPECT_TRUE(calculator_);
  }
  EXPECT_FALSE(calculator_);
}

using DesksWindowOcclusionCalculatorOverviewTest = AshTestBase;

// Tests that desk bar mini views accurately update and filter occluded windows
// from their mirrored layer trees during desk operations like moving windows
// between desks, adding new desks, switching active desks, and removing desks.
TEST_F(DesksWindowOcclusionCalculatorOverviewTest,
       DeskBarOcclusionIntegration) {
  auto* desk_controller = DesksController::Get();
  NewDesk();
  ASSERT_EQ(2u, desk_controller->desks().size());

  auto win0 = CreateWindowWithAppType(chromeos::AppType::SYSTEM_APP,
                                      gfx::Rect(0, 0, 100, 100));  // bottom
  win0->SetName("Win0");
  auto win1 = CreateWindowWithAppType(
      chromeos::AppType::SYSTEM_APP,
      gfx::Rect(0, 0, 100, 100));  // top, fully occludes win0.
  win1->SetName("Win1");

  // 1. Enter Overview
  EnterOverview();
  auto* overview_controller = OverviewController::Get();
  ASSERT_TRUE(overview_controller->InOverviewSession());

  auto* root_window = win0->GetRootWindow();
  auto* desk1 = desk_controller->desks()[0].get();
  auto* tree_owner1 = DesksTestApi::GetMirroredContentsLayerTreeForRootAndDesk(
      root_window, desk1);
  ASSERT_TRUE(tree_owner1);
  EXPECT_TRUE(HasLayerWithName(tree_owner1->root(), "Win1"));
  EXPECT_FALSE(HasLayerWithName(tree_owner1->root(), "Win0"));

  // 2. Drag window to another desk (simulate moving)
  auto* desk2 = desk_controller->desks()[1].get();
  desk_controller->MoveWindowFromActiveDeskTo(
      win1.get(), desk2, root_window,
      DesksMoveWindowFromActiveDeskSource::kDragAndDrop);

  auto* tree_owner2 = DesksTestApi::GetMirroredContentsLayerTreeForRootAndDesk(
      root_window, desk2);
  ASSERT_TRUE(tree_owner2);
  EXPECT_TRUE(HasLayerWithName(tree_owner2->root(), "Win1"));

  // win1 was moved. The new calculator fixes the stale active desk snapshot
  // bug, so win0 becomes visible.
  tree_owner1 = DesksTestApi::GetMirroredContentsLayerTreeForRootAndDesk(
      root_window, desk1);
  ASSERT_TRUE(tree_owner1);
  EXPECT_TRUE(HasLayerWithName(tree_owner1->root(), "Win0"));

  // 3. Add a new desk in overview
  auto* new_desk_button =
      GetOverviewGridForRoot(root_window)->desks_bar_view()->new_desk_button();
  LeftClickOn(new_desk_button);
  ASSERT_EQ(3u, desk_controller->desks().size());

  // 4. Switch desk while in overview
  auto* desk3 = desk_controller->desks()[2].get();
  ActivateDesk(desk3);

  auto win2 = CreateWindowWithAppType(chromeos::AppType::SYSTEM_APP,
                                      gfx::Rect(10, 10, 50, 50));
  win2->SetName("Win2");

  // 5. Delete a desk
  RemoveDesk(desk1);
  ASSERT_EQ(2u, desk_controller->desks().size());

  // Enter overview again to show the desk bar and verify mirror layers.
  EnterOverview();
  ASSERT_TRUE(overview_controller->InOverviewSession());

  // win0 from desk1 is merged into active desk (desk3).
  // win0 (100x100) and win2 (50x50) do not fully occlude each other.
  auto* tree_owner3 = DesksTestApi::GetMirroredContentsLayerTreeForRootAndDesk(
      root_window, desk3);
  ASSERT_TRUE(tree_owner3);
  EXPECT_TRUE(HasLayerWithName(tree_owner3->root(), "Win0"));
  EXPECT_TRUE(HasLayerWithName(tree_owner3->root(), "Win2"));

  // 6. Exit overview
  ExitOverview();
  ASSERT_FALSE(overview_controller->InOverviewSession());
}

TEST_F(DesksWindowOcclusionCalculatorOverviewTest,
       MirroredLayerTreeValidation) {
  auto* desk_controller = DesksController::Get();
  // Must have at least 2 desks to show mini views in clamshell overview.
  NewDesk();
  Desk* active_desk = desk_controller->desks()[0].get();

  auto* desk_container =
      active_desk->GetDeskContainerForRoot(Shell::GetPrimaryRootWindow());

  // Create a fully occluded window underneath it.
  std::unique_ptr<aura::Window> occluded_window(
      aura::test::TestWindowBuilder()
          .SetColorWindowDelegate(SK_ColorBLUE)
          .SetParent(desk_container)
          .SetBounds(gfx::Rect(100, 100, 100, 100))
          .SetWindowType(aura::client::WINDOW_TYPE_NORMAL)
          .AllowAllWindowStates()
          .Build()
          .release());
  occluded_window->SetName("OccludedWindow");
  occluded_window->TrackOcclusionState();

  // Create a completely occluding window.
  std::unique_ptr<aura::Window> occluding_window(
      aura::test::TestWindowBuilder()
          .SetColorWindowDelegate(SK_ColorRED)
          .SetParent(desk_container)
          .SetBounds(gfx::Rect(0, 0, 1000, 1000))
          .SetWindowType(aura::client::WINDOW_TYPE_NORMAL)
          .AllowAllWindowStates()
          .Build()
          .release());
  occluding_window->SetName("OccludingWindow");
  occluding_window->TrackOcclusionState();

  // Compute occlusion BEFORE overview starts so the tracker caches the
  // non-overview states. This emulates the real environment which computes
  // the state before pausing and locking the tracker for overview mode
  // animations.

  // Enter overview mode. This triggers RecreateDeskContentsMirrorLayers().
  EnterOverview();
  auto* overview_controller = OverviewController::Get();
  ASSERT_TRUE(overview_controller->InOverviewSession());

  // Fetch the resulting graphical layer tree generated by DeskPreviewView.
  auto* layer_tree_owner =
      DesksTestApi::GetMirroredContentsLayerTreeForRootAndDesk(
          Shell::GetPrimaryRootWindow(), active_desk);
  ASSERT_TRUE(layer_tree_owner);
  const ui::Layer* root_layer = layer_tree_owner->root();
  ASSERT_TRUE(root_layer);

  // The occluding window must be in the mirrored layer tree.
  EXPECT_TRUE(HasLayerWithName(root_layer, "OccludingWindow"));

  // And the fully occluded window's mirrored layer was explicitly skipped.
  EXPECT_FALSE(HasLayerWithName(root_layer, "OccludedWindow"));
}

TEST_F(DesksWindowOcclusionCalculatorOverviewTest, ShowsBackgroundDeskWindows) {
  // Create Desk 2.
  auto* desks_controller = DesksController::Get();
  desks_controller->NewDesk(DesksCreationRemovalSource::kKeyboard);
  Desk* desk1 = desks_controller->GetDeskAtIndex(0);
  Desk* desk2 = desks_controller->GetDeskAtIndex(1);

  auto* desk_container =
      desk1->GetDeskContainerForRoot(Shell::GetPrimaryRootWindow());

  // Create a fully occluded window underneath.
  std::unique_ptr<aura::Window> occluded_window(
      aura::test::TestWindowBuilder()
          .SetColorWindowDelegate(SK_ColorBLUE)
          .SetParent(desk_container)
          .SetBounds(gfx::Rect(100, 100, 100, 100))
          .SetWindowType(aura::client::WINDOW_TYPE_NORMAL)
          .AllowAllWindowStates()
          .Build()
          .release());
  occluded_window->SetName("OccludedWindow");

  // Create a completely occluding window.
  std::unique_ptr<aura::Window> occluding_window(
      aura::test::TestWindowBuilder()
          .SetColorWindowDelegate(SK_ColorRED)
          .SetParent(desk_container)
          .SetBounds(gfx::Rect(0, 0, 1000, 1000))
          .SetWindowType(aura::client::WINDOW_TYPE_NORMAL)
          .AllowAllWindowStates()
          .Build()
          .release());
  occluding_window->SetName("OccludingWindow");

  occluded_window->TrackOcclusionState();
  occluding_window->TrackOcclusionState();

  // Compute occlusion BEFORE Desk 1 is deactivated/hidden.

  // Activate Desk 2.
  ActivateDesk(desk2);
  ASSERT_FALSE(desk1->is_active());

  // Enter overview.
  EnterOverview();

  // Verify that the mirror layer for window1 on Desk 1's mini view exists.
  auto* root = Shell::GetPrimaryRootWindow();
  const ui::LayerTreeOwner* layer_tree_owner =
      DesksTestApi::GetMirroredContentsLayerTreeForRootAndDesk(root, desk1);
  ASSERT_TRUE(layer_tree_owner);

  const ui::Layer* root_layer = layer_tree_owner->root();
  ASSERT_TRUE(root_layer);

  // The occluding window must be in the mirrored layer tree.
  EXPECT_TRUE(HasLayerWithName(root_layer, "OccludingWindow"));

  // And the fully occluded window's mirrored layer was explicitly skipped.
  EXPECT_FALSE(HasLayerWithName(root_layer, "OccludedWindow"));

  // Exit overview to avoid RecreateDeskContentsMirrorLayers firing during the
  // teardown/destruction of the custom test windows since it accesses the
  // global WindowOcclusionTracker.
  ExitOverview();
}

// Regression test for crbug.com/597856329: an observer that ends overview must
// not be notified while a desk preview is being updated.
TEST_F(DesksWindowOcclusionCalculatorOverviewTest,
       UpdatingPreviewDoesNotNotifyObservers) {
  NewDesk();
  std::unique_ptr<aura::Window> window = CreateTrackedWindowOutsideDesks();
  EnterOverview();
  auto* overview_controller = OverviewController::Get();
  window->Hide();
  OcclusionChangedCallbackObserver observer(
      window.get(), base::BindLambdaForTesting([&]() { ExitOverview(); }));

  // Overview has paused occlusion tracking, so the observer is only notified
  // after that.
  DesksController::Get()->GetDeskAtIndex(0)->NotifyContentChanged();
  EXPECT_TRUE(overview_controller->InOverviewSession());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !overview_controller->InOverviewSession(); }));
}

// Same as above, but while the preview of a new desk is being created.
TEST_F(DesksWindowOcclusionCalculatorOverviewTest,
       AddingDeskDoesNotNotifyObservers) {
  NewDesk();
  std::unique_ptr<aura::Window> window = CreateTrackedWindowOutsideDesks();
  EnterOverview();
  auto* overview_controller = OverviewController::Get();
  window->Hide();
  OcclusionChangedCallbackObserver observer(
      window.get(), base::BindLambdaForTesting([&]() { ExitOverview(); }));

  NewDesk();
  EXPECT_TRUE(overview_controller->InOverviewSession());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !overview_controller->InOverviewSession(); }));
}

// Restoring a removed desk makes its windows visible again. Overview may end
// as a result, even when occlusion tracking is not paused.
TEST_F(DesksWindowOcclusionCalculatorOverviewTest,
       OverviewEndedByRestoredDeskDoesNotCrash) {
  NewDesk();
  auto* desks_controller = DesksController::Get();
  std::unique_ptr<aura::Window> window = CreateWindowWithAppType(
      chromeos::AppType::SYSTEM_APP, gfx::Rect(0, 0, 100, 100));
  window->TrackOcclusionState();
  ActivateDesk(desks_controller->GetDeskAtIndex(1));

  // The desk preview makes the window visible once occlusion tracking resumes.
  EnterOverview();
  WaitForOcclusionStateChange(window.get(),
                              aura::Window::OcclusionState::VISIBLE);
  RemoveDesk(desks_controller->GetDeskAtIndex(0),
             DeskCloseType::kCloseAllWindowsAndWait);
  WaitForOcclusionStateChange(window.get(),
                              aura::Window::OcclusionState::HIDDEN);

  OcclusionChangedCallbackObserver observer(
      window.get(), base::BindLambdaForTesting([&]() { ExitOverview(); }));
  desks_controller->MaybeCancelDeskRemoval();
  EXPECT_FALSE(OverviewController::Get()->InOverviewSession());
}

// Regression test for crbug.com/597856329: recreating the mirrored layers of an
// inactive desk while occlusion tracking is not paused must not notify
// observers of its floated window. An observer could end overview, which
// deletes the `DeskPreviewView` in the middle of the update.
TEST_F(DesksWindowOcclusionCalculatorOverviewTest,
       RecreatingMirrorLayersKeepsFloatedWindowOcclusionState) {
  NewDesk();
  auto* desks_controller = DesksController::Get();
  Desk* desk_1 = desks_controller->GetDeskAtIndex(0);

  // Float a window on the first desk, then switch to the second desk.
  std::unique_ptr<aura::Window> floated_window = CreateWindowWithAppType(
      chromeos::AppType::SYSTEM_APP, gfx::Rect(0, 0, 300, 300));
  PressAndReleaseKey(ui::VKEY_F, ui::EF_ALT_DOWN | ui::EF_COMMAND_DOWN);
  ASSERT_TRUE(WindowState::Get(floated_window.get())->IsFloated());
  floated_window->TrackOcclusionState();
  ActivateDesk(desks_controller->GetDeskAtIndex(1));

  // The desk preview forces the floated window visible. This takes effect once
  // overview unpauses occlusion tracking.
  EnterOverview();
  WaitForOcclusionStateChange(floated_window.get(),
                              aura::Window::OcclusionState::VISIBLE);

  OcclusionChangedCallbackObserver observer(
      floated_window.get(),
      base::BindLambdaForTesting([]() { ADD_FAILURE(); }));
  desk_1->NotifyContentChanged();
  EXPECT_EQ(floated_window->GetOcclusionState(),
            aura::Window::OcclusionState::VISIBLE);
}

}  // namespace ash
