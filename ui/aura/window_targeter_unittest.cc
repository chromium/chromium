// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/aura/window_targeter.h"

#include <tuple>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "ui/aura/scoped_window_targeter.h"
#include "ui/aura/test/aura_test_base.h"
#include "ui/aura/test/test_window_delegate.h"
#include "ui/aura/window.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_tree_host.h"
#include "ui/compositor/layer.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/event_target.h"
#include "ui/events/event_utils.h"
#include "ui/events/test/test_event_handler.h"
#include "ui/platform_window/platform_window_init_properties.h"

namespace aura {

// Always returns the same window.
class StaticWindowTargeter : public WindowTargeter {
 public:
  explicit StaticWindowTargeter(aura::Window* window) : window_(window) {}

  StaticWindowTargeter(const StaticWindowTargeter&) = delete;
  StaticWindowTargeter& operator=(const StaticWindowTargeter&) = delete;

  ~StaticWindowTargeter() override {}

 private:
  // aura::WindowTargeter:
  Window* FindTargetForLocatedEvent(Window* window,
                                    ui::LocatedEvent* event) override {
    return window_;
  }

  raw_ptr<Window> window_;
};

gfx::RectF GetEffectiveVisibleBoundsInRootWindow(Window* window) {
  Window* root = window->GetRootWindow();
  CHECK(window->layer());
  CHECK(root->layer());
  gfx::Transform transform;
  if (!window->layer()->GetTargetTransformRelativeTo(root->layer(), &transform))
    return gfx::RectF();
  return transform.MapRect(gfx::RectF(gfx::SizeF(window->bounds().size())));
}

using WindowTargeterTest = test::AuraTestBase;

TEST_F(WindowTargeterTest, Basic) {
  test::TestWindowDelegate delegate;
  std::unique_ptr<Window> window(
      CreateNormalWindow(1, root_window(), &delegate));
  Window* one = CreateNormalWindow(2, window.get(), &delegate);
  Window* two = CreateNormalWindow(3, window.get(), &delegate);

  window->SetBounds(gfx::Rect(0, 0, 1000, 1000));
  one->SetBounds(gfx::Rect(0, 0, 500, 100));
  two->SetBounds(gfx::Rect(501, 0, 500, 1000));

  root_window()->Show();

  ui::test::TestEventHandler handler;
  one->AddPreTargetHandler(&handler);

  ui::MouseEvent press(ui::EventType::kMousePressed, gfx::Point(20, 20),
                       gfx::Point(20, 20), ui::EventTimeForNow(), ui::EF_NONE,
                       ui::EF_NONE);
  DispatchEventUsingWindowDispatcher(&press);
  EXPECT_EQ(1, handler.num_mouse_events());

  handler.Reset();
  DispatchEventUsingWindowDispatcher(&press);
  EXPECT_EQ(1, handler.num_mouse_events());

  one->RemovePreTargetHandler(&handler);
}

TEST_F(WindowTargeterTest, FindTargetInRootWindow) {
  WindowTargeter targeter;

  display::Display display =
      display::Screen::Get()->GetDisplayNearestWindow(root_window());
  EXPECT_EQ(display.bounds(), root_window()->GetBoundsInScreen());

  // Mouse and touch presses inside the display yield null targets.
  gfx::Point inside = display.bounds().CenterPoint();
  ui::MouseEvent mouse1(ui::EventType::kMousePressed, inside, inside,
                        ui::EventTimeForNow(), ui::EF_NONE, ui::EF_NONE);
  ui::TouchEvent touch1(ui::EventType::kTouchPressed, inside,
                        ui::EventTimeForNow(), ui::PointerDetails());
  touch1.set_root_location(inside);
  EXPECT_EQ(nullptr, targeter.FindTargetInRootWindow(root_window(), mouse1));
  EXPECT_EQ(nullptr, targeter.FindTargetInRootWindow(root_window(), touch1));

  // Touch presses outside the display yields the root window as a target.
  gfx::Point outside(display.bounds().right() + 10, inside.y());
  ui::MouseEvent mouse2(ui::EventType::kMousePressed, outside, outside,
                        ui::EventTimeForNow(), ui::EF_NONE, ui::EF_NONE);
  ui::TouchEvent touch2(ui::EventType::kTouchPressed, outside,
                        ui::EventTimeForNow(), ui::PointerDetails());
  touch2.set_root_location(outside);
  EXPECT_EQ(nullptr, targeter.FindTargetInRootWindow(root_window(), mouse2));
  EXPECT_EQ(root_window(),
            targeter.FindTargetInRootWindow(root_window(), touch2));
}

TEST_F(WindowTargeterTest, ScopedWindowTargeter) {
  test::TestWindowDelegate delegate;
  std::unique_ptr<Window> window(
      CreateNormalWindow(1, root_window(), &delegate));
  Window* child = CreateNormalWindow(2, window.get(), &delegate);

  window->SetBounds(gfx::Rect(30, 30, 100, 100));
  child->SetBounds(gfx::Rect(20, 20, 50, 50));
  root_window()->Show();

  ui::EventTarget* root = root_window();
  ui::EventTargeter* targeter = root->GetEventTargeter();

  gfx::Point event_location(60, 60);
  {
    ui::MouseEvent mouse(ui::EventType::kMouseMoved, event_location,
                         event_location, ui::EventTimeForNow(), ui::EF_NONE,
                         ui::EF_NONE);
    EXPECT_EQ(child, targeter->FindTargetForEvent(root, &mouse));
  }

  // Install a targeter on |window| so that the events never reach the child.
  std::unique_ptr<ScopedWindowTargeter> scoped_targeter(
      new ScopedWindowTargeter(window.get(),
                               std::unique_ptr<WindowTargeter>(
                                   new StaticWindowTargeter(window.get()))));
  {
    ui::MouseEvent mouse(ui::EventType::kMouseMoved, event_location,
                         event_location, ui::EventTimeForNow(), ui::EF_NONE,
                         ui::EF_NONE);
    EXPECT_EQ(window.get(), targeter->FindTargetForEvent(root, &mouse));
  }
  scoped_targeter.reset();
  {
    ui::MouseEvent mouse(ui::EventType::kMouseMoved, event_location,
                         event_location, ui::EventTimeForNow(), ui::EF_NONE,
                         ui::EF_NONE);
    EXPECT_EQ(child, targeter->FindTargetForEvent(root, &mouse));
  }
}

// Test that ScopedWindowTargeter does not crash if the window for which it
// replaces the targeter gets destroyed before it does.
TEST_F(WindowTargeterTest, ScopedWindowTargeterWindowDestroyed) {
  test::TestWindowDelegate delegate;
  std::unique_ptr<Window> window(
      CreateNormalWindow(1, root_window(), &delegate));
  std::unique_ptr<ScopedWindowTargeter> scoped_targeter(
      new ScopedWindowTargeter(window.get(),
                               std::unique_ptr<aura::WindowTargeter>(
                                   new StaticWindowTargeter(window.get()))));

  window.reset();
  scoped_targeter.reset();

  // We did not crash!
}

// Test that destroying a ScopedWindowTargeter while its window is being
// destroyed (e.g. from WindowDelegate teardown callbacks before WindowObservers
// receive OnWindowDestroyed()) removes its observer without attempting to
// restore the targeter on the destroying window.
TEST_F(WindowTargeterTest, ScopedWindowTargeterResetDuringWindowDestruction) {
  class ResetTargeterDelegate : public test::TestWindowDelegate {
   public:
    explicit ResetTargeterDelegate(bool reset_on_destroying)
        : reset_on_destroying_(reset_on_destroying) {}

    void set_scoped_targeter(
        std::unique_ptr<ScopedWindowTargeter> scoped_targeter) {
      scoped_targeter_ = std::move(scoped_targeter);
    }

    bool reset_called() const { return reset_called_; }

    void OnWindowDestroying(Window* window) override {
      if (reset_on_destroying_) {
        scoped_targeter_.reset();
        reset_called_ = true;
      }
    }

    void OnWindowDestroyed(Window* window) override {
      if (!reset_on_destroying_) {
        scoped_targeter_.reset();
        reset_called_ = true;
      }
    }

   private:
    const bool reset_on_destroying_;
    bool reset_called_ = false;
    std::unique_ptr<ScopedWindowTargeter> scoped_targeter_;
  };

  for (bool reset_on_destroying : {true, false}) {
    ResetTargeterDelegate delegate(reset_on_destroying);
    std::unique_ptr<Window> window(
        CreateNormalWindow(1, root_window(), &delegate));
    window->SetEventTargeter(std::make_unique<WindowTargeter>());
    delegate.set_scoped_targeter(std::make_unique<ScopedWindowTargeter>(
        window.get(), std::make_unique<StaticWindowTargeter>(window.get())));
    window.reset();
    EXPECT_TRUE(delegate.reset_called());
  }
}

TEST_F(WindowTargeterTest, TargetTransformedWindow) {
  root_window()->Show();

  test::TestWindowDelegate delegate;
  std::unique_ptr<Window> window(
      CreateNormalWindow(2, root_window(), &delegate));

  const gfx::Rect window_bounds(100, 20, 400, 80);
  window->SetBounds(window_bounds);

  ui::EventTarget* root_target = root_window();
  ui::EventTargeter* targeter = root_target->GetEventTargeter();
  gfx::Point event_location(490, 50);
  {
    ui::MouseEvent mouse(ui::EventType::kMouseMoved, event_location,
                         event_location, ui::EventTimeForNow(), ui::EF_NONE,
                         ui::EF_NONE);
    EXPECT_EQ(window.get(), targeter->FindTargetForEvent(root_target, &mouse));
  }

  // Scale |window| by 50%. This should move it away from underneath
  // |event_location|, so an event in that location will not be targeted to it.
  gfx::Transform transform;
  transform.Scale(0.5, 0.5);
  window->SetTransform(transform);
  EXPECT_EQ(gfx::RectF(100, 20, 200, 40).ToString(),
            GetEffectiveVisibleBoundsInRootWindow(window.get()).ToString());
  {
    ui::MouseEvent mouse(ui::EventType::kMouseMoved, event_location,
                         event_location, ui::EventTimeForNow(), ui::EF_NONE,
                         ui::EF_NONE);
    EXPECT_EQ(root_window(), targeter->FindTargetForEvent(root_target, &mouse));
  }

  transform = gfx::Transform();
  transform.Translate(200, 10);
  transform.Scale(0.5, 0.5);
  window->SetTransform(transform);
  EXPECT_EQ(gfx::RectF(300, 30, 200, 40).ToString(),
            GetEffectiveVisibleBoundsInRootWindow(window.get()).ToString());
  {
    ui::MouseEvent mouse(ui::EventType::kMouseMoved, event_location,
                         event_location, ui::EventTimeForNow(), ui::EF_NONE,
                         ui::EF_NONE);
    EXPECT_EQ(window.get(), targeter->FindTargetForEvent(root_target, &mouse));
  }
}

class IdCheckingEventTargeter : public WindowTargeter {
 public:
  explicit IdCheckingEventTargeter(int id) : id_(id) {}
  ~IdCheckingEventTargeter() override {}

 protected:
  // WindowTargeter:
  bool SubtreeShouldBeExploredForEvent(Window* window,
                                       const ui::LocatedEvent& event) override {
    return (window->GetId() == id_ &&
            WindowTargeter::SubtreeShouldBeExploredForEvent(window, event));
  }

 private:
  int id_;
};

TEST_F(WindowTargeterTest, Bounds) {
  test::TestWindowDelegate delegate;
  std::unique_ptr<Window> parent(
      CreateNormalWindow(1, root_window(), &delegate));
  std::unique_ptr<Window> child(CreateNormalWindow(1, parent.get(), &delegate));
  std::unique_ptr<Window> grandchild(
      CreateNormalWindow(1, child.get(), &delegate));

  parent->SetBounds(gfx::Rect(0, 0, 30, 30));
  child->SetBounds(gfx::Rect(5, 5, 20, 20));
  grandchild->SetBounds(gfx::Rect(5, 5, 5, 5));

  ASSERT_EQ(1u, root_window()->children().size());
  ASSERT_EQ(1u, root_window()->children()[0]->children().size());
  ASSERT_EQ(1u, root_window()->children()[0]->children()[0]->children().size());

  Window* parent_r = root_window()->children()[0];
  Window* child_r = parent_r->children()[0];
  Window* grandchild_r = child_r->children()[0];

  ui::EventTarget* root_target = root_window();
  ui::EventTargeter* targeter = root_target->GetEventTargeter();

  // Dispatch a mouse event that falls on the parent, but not on the child. When
  // the default event-targeter used, the event will still reach |grandchild|,
  // because the default targeter does not look at the bounds.
  ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(1, 1),
                       gfx::Point(1, 1), ui::EventTimeForNow(), ui::EF_NONE,
                       ui::EF_NONE);
  EXPECT_EQ(parent_r, targeter->FindTargetForEvent(root_target, &mouse));

  // Install a targeter on the |child| that looks at the window id as well
  // as the bounds and makes sure the event reaches the target only if the id of
  // the window is equal to 2 (incorrect). This causes the event to get handled
  // by |parent|.
  ui::MouseEvent mouse2(ui::EventType::kMouseMoved, gfx::Point(8, 8),
                        gfx::Point(8, 8), ui::EventTimeForNow(), ui::EF_NONE,
                        ui::EF_NONE);
  std::unique_ptr<aura::WindowTargeter> original_targeter =
      child_r->SetEventTargeter(std::make_unique<IdCheckingEventTargeter>(2));
  EXPECT_EQ(parent_r, targeter->FindTargetForEvent(root_target, &mouse2));

  // Now install a targeter on the |child| that looks at the window id as well
  // as the bounds and makes sure the event reaches the target only if the id of
  // the window is equal to 1 (correct).
  ui::MouseEvent mouse3(ui::EventType::kMouseMoved, gfx::Point(8, 8),
                        gfx::Point(8, 8), ui::EventTimeForNow(), ui::EF_NONE,
                        ui::EF_NONE);
  child_r->SetEventTargeter(std::make_unique<IdCheckingEventTargeter>(1));
  EXPECT_EQ(child_r, targeter->FindTargetForEvent(root_target, &mouse3));

  // restore original WindowTargeter for |child|.
  child_r->SetEventTargeter(std::move(original_targeter));

  // Target |grandchild| location.
  ui::MouseEvent second(ui::EventType::kMouseMoved, gfx::Point(12, 12),
                        gfx::Point(12, 12), ui::EventTimeForNow(), ui::EF_NONE,
                        ui::EF_NONE);
  EXPECT_EQ(grandchild_r, targeter->FindTargetForEvent(root_target, &second));

  // Target |child| location.
  ui::MouseEvent third(ui::EventType::kMouseMoved, gfx::Point(8, 8),
                       gfx::Point(8, 8), ui::EventTimeForNow(), ui::EF_NONE,
                       ui::EF_NONE);
  EXPECT_EQ(child_r, targeter->FindTargetForEvent(root_target, &third));
}

TEST_F(WindowTargeterTest, NonFullyContainedBounds) {
  test::TestWindowDelegate delegate;
  std::unique_ptr<Window> parent(
      CreateNormalWindow(1, root_window(), &delegate));
  std::unique_ptr<Window> child(CreateNormalWindow(1, parent.get(), &delegate));

  parent->SetBounds(gfx::Rect(0, 0, 30, 30));
  child->SetBounds(gfx::Rect(15, 15, 5, 100));

  auto* targeter =
      static_cast<ui::EventTarget*>(root_window())->GetEventTargeter();

  ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(17, 75),
                       gfx::Point(17, 75), ui::EventTimeForNow(), ui::EF_NONE,
                       ui::EF_NONE);
  EXPECT_EQ(child.get(), targeter->FindTargetForEvent(root_window(), &mouse));
}

TEST_F(WindowTargeterTest, NonFullyContainedBoundsWithMasksToBounds) {
  test::TestWindowDelegate delegate;
  std::unique_ptr<Window> parent(
      CreateNormalWindow(1, root_window(), &delegate));
  std::unique_ptr<Window> child(CreateNormalWindow(1, parent.get(), &delegate));

  parent->SetBounds(gfx::Rect(0, 0, 30, 30));
  parent->layer()->SetMasksToBounds(true);
  child->SetBounds(gfx::Rect(15, 15, 5, 100));

  auto* targeter =
      static_cast<ui::EventTarget*>(root_window())->GetEventTargeter();

  ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(17, 75),
                       gfx::Point(17, 75), ui::EventTimeForNow(), ui::EF_NONE,
                       ui::EF_NONE);
  EXPECT_EQ(root_window(), targeter->FindTargetForEvent(root_window(), &mouse));
}

class IgnoreWindowTargeter : public WindowTargeter {
 public:
  IgnoreWindowTargeter() {}
  ~IgnoreWindowTargeter() override {}

 private:
  // WindowTargeter:
  bool SubtreeShouldBeExploredForEvent(Window* window,
                                       const ui::LocatedEvent& event) override {
    return false;
  }
};

// Verifies that an EventTargeter installed on an EventTarget can dictate
// whether the target itself can process an event.
TEST_F(WindowTargeterTest, TargeterChecksOwningEventTarget) {
  test::TestWindowDelegate delegate;
  std::unique_ptr<Window> child(
      CreateNormalWindow(1, root_window(), &delegate));

  ui::EventTarget* root_target = root_window();
  ui::EventTargeter* targeter = root_target->GetEventTargeter();

  ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(10, 10),
                       gfx::Point(10, 10), ui::EventTimeForNow(), ui::EF_NONE,
                       ui::EF_NONE);
  EXPECT_EQ(child.get(), targeter->FindTargetForEvent(root_target, &mouse));

  // Install an event targeter on |child| which always prevents the target from
  // receiving event.
  child->SetEventTargeter(std::make_unique<IgnoreWindowTargeter>());

  ui::MouseEvent mouse2(ui::EventType::kMouseMoved, gfx::Point(10, 10),
                        gfx::Point(10, 10), ui::EventTimeForNow(), ui::EF_NONE,
                        ui::EF_NONE);
  EXPECT_EQ(root_window(), targeter->FindTargetForEvent(root_target, &mouse2));
}

TEST_F(WindowTargeterTest, LayerClipRect) {
  test::TestWindowDelegate delegate;
  std::unique_ptr<Window> child(
      CreateNormalWindow(1, root_window(), &delegate));
  child->SetBounds(gfx::Rect(0, 0, 100, 100));

  ui::EventTarget* root_target = root_window();
  ui::EventTargeter* targeter = root_target->GetEventTargeter();

  // Initially no clip, should target child.
  ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(50, 50),
                       gfx::Point(50, 50), ui::EventTimeForNow(), ui::EF_NONE,
                       ui::EF_NONE);
  EXPECT_EQ(child.get(), targeter->FindTargetForEvent(root_target, &mouse));

  // Set clip rect on child layer.
  child->layer()->SetClipRect(gfx::Rect(10, 10, 80, 80));

  // Event inside clip should target child.
  ui::MouseEvent mouse_inside(ui::EventType::kMouseMoved, gfx::Point(50, 50),
                              gfx::Point(50, 50), ui::EventTimeForNow(),
                              ui::EF_NONE, ui::EF_NONE);
  EXPECT_EQ(child.get(),
            targeter->FindTargetForEvent(root_target, &mouse_inside));

  // Event outside clip (but inside window bounds) should target root.
  ui::MouseEvent mouse_outside(ui::EventType::kMouseMoved, gfx::Point(5, 5),
                               gfx::Point(5, 5), ui::EventTimeForNow(),
                               ui::EF_NONE, ui::EF_NONE);
  EXPECT_EQ(root_window(),
            targeter->FindTargetForEvent(root_target, &mouse_outside));
}

// Verifies that touch proximity targeting in GestureRecognizer only considers
// consumers in the dispatching root window, so touches at matching root-local
// coordinates on different roots do not steal targets from each other.
TEST_F(WindowTargeterTest, TouchProximityIgnoresOtherRootWindow) {
  host()->SetBoundsInPixels(gfx::Rect(0, 0, 200, 200));
  test::TestWindowDelegate delegate1;
  std::unique_ptr<Window> window1(
      CreateNormalWindow(1, root_window(), &delegate1));
  window1->SetBounds(gfx::Rect(0, 0, 100, 100));
  root_window()->Show();

  std::unique_ptr<WindowTreeHost> second_host = WindowTreeHost::Create(
      ui::PlatformWindowInitProperties{gfx::Rect(300, 0, 100, 100)});
  second_host->InitHost();
  second_host->window()->Show();
  test::TestWindowDelegate delegate2;
  std::unique_ptr<Window> window2(
      CreateNormalWindow(2, second_host->window(), &delegate2));
  window2->SetBounds(gfx::Rect(40, 0, 60, 100));

  ui::test::TestEventHandler handler1;
  ui::test::TestEventHandler handler2;
  base::ScopedObservation<ui::EventTarget, ui::EventHandler> observation1(
      &handler1);
  observation1.Observe(window1.get());
  base::ScopedObservation<ui::EventTarget, ui::EventHandler> observation2(
      &handler2);
  observation2.Observe(window2.get());

  // Active touch on root 1 at root-local (20, 20).
  ui::TouchEvent press1(ui::EventType::kTouchPressed, gfx::Point(20, 20),
                        ui::EventTimeForNow(),
                        ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  DispatchEventUsingWindowDispatcher(&press1);
  ASSERT_EQ(1, handler1.num_touch_events());

  // Touch on root 2 at (50, 20) hits window2 rather than snapping to window1.
  ui::TouchEvent press2(ui::EventType::kTouchPressed, gfx::Point(50, 20),
                        ui::EventTimeForNow(),
                        ui::PointerDetails(ui::EventPointerType::kTouch, 1));
  std::ignore = second_host->dispatcher()->OnEventFromSource(&press2);
  EXPECT_EQ(1, handler1.num_touch_events());
  EXPECT_EQ(1, handler2.num_touch_events());

  // A second touch on root 2 at (20, 20) is outside window2 and at distance 0
  // from window1's root-local touch, yet snaps to window2 (same root).
  ui::TouchEvent press3(ui::EventType::kTouchPressed, gfx::Point(20, 20),
                        ui::EventTimeForNow(),
                        ui::PointerDetails(ui::EventPointerType::kTouch, 2));
  std::ignore = second_host->dispatcher()->OnEventFromSource(&press3);
  EXPECT_EQ(1, handler1.num_touch_events());
  EXPECT_EQ(2, handler2.num_touch_events());
}

namespace {

class FixedShapeWindowTargeter : public WindowTargeter {
 public:
  FixedShapeWindowTargeter(const Window* shaped_window, HitTestRects rects)
      : shaped_window_(shaped_window), rects_(std::move(rects)) {}
  FixedShapeWindowTargeter(const FixedShapeWindowTargeter&) = delete;
  FixedShapeWindowTargeter& operator=(const FixedShapeWindowTargeter&) = delete;
  ~FixedShapeWindowTargeter() override = default;

 private:
  // WindowTargeter:
  std::unique_ptr<HitTestRects> GetExtraHitTestShapeRects(
      Window* target) const override {
    if (target != shaped_window_) {
      return nullptr;
    }
    return std::make_unique<HitTestRects>(rects_);
  }

  const raw_ptr<const Window> shaped_window_;
  const HitTestRects rects_;
};

}  // namespace

// Verifies that GetExtraHitTestShapeRects() is consulted per target in the
// subtree: returning nullptr for descendants avoids applying the parent's shape
// in child-local coordinates, while returning shape rects for a descendant
// applies them in that descendant's coordinates.
TEST_F(WindowTargeterTest, ExtraHitTestShapeRectsAppliedPerTarget) {
  test::TestWindowDelegate delegate;
  std::unique_ptr<Window> parent(
      CreateNormalWindow(1, root_window(), &delegate));
  std::unique_ptr<Window> child(CreateNormalWindow(2, parent.get(), &delegate));

  parent->SetBounds(gfx::Rect(0, 0, 200, 200));
  child->SetBounds(gfx::Rect(50, 50, 100, 100));

  // Shape covering a 200x200 area minus a hole at (10, 10, 20, 20). Those hole
  // coordinates match (60, 60, 20, 20) in `parent` space when interpreted in
  // `child`-local coordinates.
  const WindowTargeter::HitTestRects shape_rects = {
      gfx::Rect(0, 0, 200, 10),
      gfx::Rect(0, 30, 200, 170),
      gfx::Rect(0, 10, 10, 20),
      gfx::Rect(30, 10, 170, 20),
  };

  ui::EventTarget* root_target = root_window();
  ui::EventTargeter* targeter = root_target->GetEventTargeter();

  // When the targeter returns shape rects only for `parent` (and nullptr for
  // `child`), `parent`'s hole falls through while `child` is unaffected.
  {
    ScopedWindowTargeter scoped_targeter(
        parent.get(),
        std::make_unique<FixedShapeWindowTargeter>(parent.get(), shape_rects));

    // An event inside the hole in `parent` space falls through to
    // `root_window`.
    {
      ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(15, 15),
                           gfx::Point(15, 15), ui::EventTimeForNow(),
                           ui::EF_NONE, ui::EF_NONE);
      EXPECT_EQ(root_window(),
                targeter->FindTargetForEvent(root_target, &mouse));
    }

    // An event at `parent`-local (65, 65) = `child`-local (15, 15) is inside
    // `parent`'s shape and inside `child`; it must target `child` rather than
    // failing `parent`'s shape test in `child`-local coordinates.
    {
      ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(65, 65),
                           gfx::Point(65, 65), ui::EventTimeForNow(),
                           ui::EF_NONE, ui::EF_NONE);
      EXPECT_EQ(child.get(), targeter->FindTargetForEvent(root_target, &mouse));
    }

    // A child extending outside `parent`'s bounds must also not be filtered by
    // `parent`'s shape rects in `child`-local coordinates.
    child->SetBounds(gfx::Rect(50, 50, 200, 200));
    {
      ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(220, 220),
                           gfx::Point(220, 220), ui::EventTimeForNow(),
                           ui::EF_NONE, ui::EF_NONE);
      EXPECT_EQ(child.get(), targeter->FindTargetForEvent(root_target, &mouse));
    }
  }

  // When the targeter installed on `parent` returns shape rects for `child`
  // (and nullptr for `parent`), the shape applies to `child` in `child`-local
  // coordinates.
  child->SetBounds(gfx::Rect(50, 50, 100, 100));
  {
    ScopedWindowTargeter scoped_targeter(
        parent.get(),
        std::make_unique<FixedShapeWindowTargeter>(child.get(), shape_rects));

    // Inside `parent` (and matching the hole coordinates in `parent` space),
    // `parent` has no shape so it is targeted.
    {
      ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(15, 15),
                           gfx::Point(15, 15), ui::EventTimeForNow(),
                           ui::EF_NONE, ui::EF_NONE);
      EXPECT_EQ(parent.get(),
                targeter->FindTargetForEvent(root_target, &mouse));
    }

    // Inside `child`'s hole at `child`-local (15, 15) = `parent`-local
    // (65, 65), the event falls through `child` to `parent`.
    {
      ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(65, 65),
                           gfx::Point(65, 65), ui::EventTimeForNow(),
                           ui::EF_NONE, ui::EF_NONE);
      EXPECT_EQ(parent.get(),
                targeter->FindTargetForEvent(root_target, &mouse));
    }

    // Outside `child`'s hole at `child`-local (5, 5) = `parent`-local (55, 55),
    // the event targets `child`.
    {
      ui::MouseEvent mouse(ui::EventType::kMouseMoved, gfx::Point(55, 55),
                           gfx::Point(55, 55), ui::EventTimeForNow(),
                           ui::EF_NONE, ui::EF_NONE);
      EXPECT_EQ(child.get(), targeter->FindTargetForEvent(root_target, &mouse));
    }
  }
}

}  // namespace aura
