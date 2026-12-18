// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/accessibility/chromevox/touch_exploration_manager.h"

#include <memory>
#include <utility>

#include "ash/accessibility/accessibility_controller.h"
#include "ash/accessibility/test_accessibility_controller_client.h"
#include "ash/keyboard/ui/keyboard_ui_controller.h"
#include "ash/keyboard/ui/test/keyboard_test_util.h"
#include "ash/public/cpp/shell_window_ids.h"
#include "ash/root_window_controller.h"
#include "ash/shell.h"
#include "ash/test/ash_test_base.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/time/time.h"
#include "chromeos/ash/components/audio/cras_audio_handler.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_dispatcher.h"
#include "ui/events/event_handler.h"
#include "ui/events/event_utils.h"
#include "ui/events/gesture_detection/gesture_detector.h"
#include "ui/events/pointer_details.h"
#include "ui/events/test/events_test_utils.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/widget/widget.h"

namespace ash {

namespace {

// Invokes a callback when a touch event arrives on the root window.
class CallbackTouchHandler : public ui::EventHandler {
 public:
  explicit CallbackTouchHandler(
      base::RepeatingCallback<void(const ui::TouchEvent&)> on_touch)
      : on_touch_(std::move(on_touch)) {}
  CallbackTouchHandler(const CallbackTouchHandler&) = delete;
  CallbackTouchHandler& operator=(const CallbackTouchHandler&) = delete;
  ~CallbackTouchHandler() override = default;

  void OnTouchEvent(ui::TouchEvent* event) override {
    if (on_touch_) {
      on_touch_.Run(*event);
    }
  }

 private:
  const base::RepeatingCallback<void(const ui::TouchEvent&)> on_touch_;
};

// Creates a visible widget in the accessibility bubble container (which stacks
// above the virtual keyboard) covering `bounds_in_root` with a button that runs
// `on_pressed` on tap.
std::unique_ptr<views::Widget> CreateOverlayButtonWidget(
    aura::Window* root_window,
    const gfx::Rect& bounds_in_root,
    base::RepeatingClosure on_pressed) {
  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.parent = Shell::GetContainer(
      root_window, kShellWindowId_AccessibilityBubbleContainer);
  params.bounds = bounds_in_root;
  params.activatable = views::Widget::InitParams::Activatable::kNo;
  widget->Init(std::move(params));

  views::LabelButton* button = widget->SetContentsView(
      std::make_unique<views::LabelButton>(std::move(on_pressed), u"Action"));
  widget->Show();
  widget->LayoutRootViewIfNecessary();
  EXPECT_FALSE(button->bounds().IsEmpty());
  return widget;
}

ui::EventDispatchDetails DispatchTouch(aura::Window* root_window,
                                       ui::EventType type,
                                       const gfx::Point& location_in_root,
                                       base::TimeTicks timestamp,
                                       int touch_id = 0) {
  ui::TouchEvent touch_event(
      type, location_in_root, timestamp,
      ui::PointerDetails(ui::EventPointerType::kTouch, touch_id));
  ui::EventSourceTestApi event_source_test(
      root_window->GetHost()->GetEventSource());
  return event_source_test.SendEventToSink(&touch_event);
}

}  // namespace

class TouchExplorationManagerTest : public AshTestBase {
 protected:
  struct ActionOverlay {
    std::unique_ptr<views::Widget> widget;
    gfx::Point tap_point;
    // Declared after `widget` so teardown disables the virtual keyboard before
    // destroying the overlay widget.
    base::ScopedClosureRunner disable_keyboard;
  };

  // Enables Spoken Feedback and the virtual keyboard on an 800x600 display,
  // then overlays a button over the keyboard's lift-activation bounds that
  // invokes `on_pressed` when tapped.
  void SetUpKeyboardActionOverlay(ActionOverlay& overlay,
                                  base::RepeatingClosure on_pressed) {
    UpdateDisplay("800x600");
    AccessibilityController* a11y_controller =
        Shell::Get()->accessibility_controller();
    a11y_controller->SetSpokenFeedbackEnabled(true, A11Y_NOTIFICATION_NONE);
    ASSERT_TRUE(a11y_controller->spoken_feedback().enabled());

    SetVirtualKeyboardEnabled(true);
    // base::Unretained(this) is safe because `overlay` is stack-allocated in
    // each test, so its `disable_keyboard` runner runs before fixture teardown.
    overlay.disable_keyboard = base::ScopedClosureRunner(
        base::BindOnce(&TouchExplorationManagerTest::SetVirtualKeyboardEnabled,
                       base::Unretained(this), false));
    keyboard::KeyboardUIController* keyboard_controller =
        keyboard::KeyboardUIController::Get();
    keyboard_controller->ShowKeyboard(/*lock=*/true);
    ASSERT_TRUE(keyboard::test::WaitUntilShown());

    const gfx::Rect kb_bounds = keyboard_controller->visual_bounds_in_root();
    ASSERT_FALSE(kb_bounds.IsEmpty());

    overlay.widget = CreateOverlayButtonWidget(
        Shell::GetPrimaryRootWindow(), kb_bounds, std::move(on_pressed));
    overlay.tap_point = kb_bounds.CenterPoint();
  }
};

TEST_F(TouchExplorationManagerTest, AdjustSound) {
  RootWindowController* controller = Shell::GetPrimaryRootWindowController();
  TouchExplorationManager touch_exploration_manager(controller);
  auto* audio_handler = CrasAudioHandler::Get();

  touch_exploration_manager.SetOutputLevel(10);
  EXPECT_EQ(audio_handler->GetOutputVolumePercent(), 10);
  EXPECT_FALSE(audio_handler->IsOutputMuted());

  touch_exploration_manager.SetOutputLevel(100);
  EXPECT_EQ(audio_handler->GetOutputVolumePercent(), 100);
  EXPECT_FALSE(audio_handler->IsOutputMuted());

  touch_exploration_manager.SetOutputLevel(0);
  EXPECT_EQ(audio_handler->GetOutputVolumePercent(), 0);
  EXPECT_TRUE(audio_handler->IsOutputMuted());

  touch_exploration_manager.SetOutputLevel(-10);
  EXPECT_EQ(audio_handler->GetOutputVolumePercent(), 0);
  EXPECT_TRUE(audio_handler->IsOutputMuted());
}

TEST_F(TouchExplorationManagerTest, HandleAccessibilityGesture) {
  RootWindowController* controller = Shell::GetPrimaryRootWindowController();
  TouchExplorationManager touch_exploration_manager(controller);
  TestAccessibilityControllerClient client;

  touch_exploration_manager.HandleAccessibilityGesture(
      ax::mojom::Gesture::kClick, gfx::PointF());
  EXPECT_EQ(ax::mojom::Gesture::kClick, client.last_a11y_gesture());

  touch_exploration_manager.HandleAccessibilityGesture(
      ax::mojom::Gesture::kSwipeLeft1, gfx::PointF());
  EXPECT_EQ(ax::mojom::Gesture::kSwipeLeft1, client.last_a11y_gesture());
}

// Verifies that disabling Spoken Feedback during TOUCH_EXPLORATION lift
// activation defers controller teardown until RewriteEvent unwinds and allows
// a follow-up real tap with the same touch ID.
TEST_F(TouchExplorationManagerTest,
       InTouchExplorationDisablingSpokenFeedbackDefersTeardown) {
  int click_count = 0;
  ActionOverlay overlay;
  ASSERT_NO_FATAL_FAILURE(SetUpKeyboardActionOverlay(
      overlay,
      base::BindRepeating(
          [](int* clicks) {
            ++(*clicks);
            Shell::Get()->accessibility_controller()->SetSpokenFeedbackEnabled(
                false, A11Y_NOTIFICATION_NONE);
          },
          &click_count)));

  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  const base::TimeTicks start_time = ui::EventTimeForNow();
  const ui::GestureDetector::Config gesture_config;

  // Press, then move after double_tap_timeout so RewriteEvent runs the late
  // tap timer and enters TOUCH_EXPLORATION.
  EXPECT_FALSE(DispatchTouch(root_window, ui::EventType::kTouchPressed,
                             overlay.tap_point, start_time)
                   .dispatcher_destroyed);
  const base::TimeTicks explore_time =
      start_time + gesture_config.double_tap_timeout + base::Milliseconds(10);
  EXPECT_FALSE(DispatchTouch(root_window, ui::EventType::kTouchMoved,
                             overlay.tap_point, explore_time)
                   .dispatcher_destroyed);

  const base::TimeTicks release_time = explore_time + base::Milliseconds(10);
  const ui::EventDispatchDetails release_details =
      DispatchTouch(root_window, ui::EventType::kTouchReleased,
                    overlay.tap_point, release_time);
  EXPECT_FALSE(release_details.dispatcher_destroyed);
  EXPECT_TRUE(release_details.event_discarded);
  EXPECT_FALSE(
      Shell::Get()->accessibility_controller()->spoken_feedback().enabled());
  EXPECT_EQ(1, click_count);

  // A follow-up real tap with the same touch ID must pass straight through to
  // the button (confirming teardown ran and Aura has no stuck active touch).
  const base::TimeTicks next_tap_time = release_time + base::Milliseconds(500);
  const ui::EventDispatchDetails next_press =
      DispatchTouch(root_window, ui::EventType::kTouchPressed,
                    overlay.tap_point, next_tap_time);
  const ui::EventDispatchDetails next_release =
      DispatchTouch(root_window, ui::EventType::kTouchReleased,
                    overlay.tap_point, next_tap_time + base::Milliseconds(10));
  EXPECT_FALSE(next_press.event_discarded);
  EXPECT_FALSE(next_release.event_discarded);
  EXPECT_EQ(2, click_count);
}

// Verifies that when a nested RewriteEvent disables Spoken Feedback while an
// outer RewriteEvent is active, teardown stays deferred until the outermost
// RewriteEvent unwinds.
TEST_F(TouchExplorationManagerTest,
       NestedRewriteEventDefersTeardownUntilOutermostExit) {
  UpdateDisplay("800x600");
  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  const base::TimeTicks pre_enable_time = ui::EventTimeForNow();
  // Press touch_id 5 before enabling Spoken Feedback so Aura tracks it while
  // TouchExplorationController does not (letting a later move pass through
  // inside an inner RewriteEvent frame).
  EXPECT_FALSE(DispatchTouch(root_window, ui::EventType::kTouchPressed,
                             gfx::Point(10, 10), pre_enable_time,
                             /*touch_id=*/5)
                   .dispatcher_destroyed);

  int click_count = 0;
  ActionOverlay overlay;
  ASSERT_NO_FATAL_FAILURE(SetUpKeyboardActionOverlay(
      overlay,
      base::BindRepeating([](int* clicks) { ++(*clicks); }, &click_count)));

  const base::TimeTicks start_time = pre_enable_time + base::Milliseconds(10);
  const ui::GestureDetector::Config gesture_config;

  // Enter TOUCH_EXPLORATION on touch_id 0.
  EXPECT_FALSE(DispatchTouch(root_window, ui::EventType::kTouchPressed,
                             overlay.tap_point, start_time)
                   .dispatcher_destroyed);
  const base::TimeTicks explore_time =
      start_time + gesture_config.double_tap_timeout + base::Milliseconds(10);
  EXPECT_FALSE(DispatchTouch(root_window, ui::EventType::kTouchMoved,
                             overlay.tap_point, explore_time)
                   .dispatcher_destroyed);

  // When the outer release dispatches its synthetic kTouchPressed, re-enter
  // RewriteEvent with touch_id 5 before disabling Spoken Feedback. Inside that
  // inner RewriteEvent's pass-through delivery, disable Spoken Feedback so
  // inner exit must keep the controller alive until outer RewriteEvent exits.
  bool outer_triggered = false;
  bool inner_disabled = false;
  CallbackTouchHandler handler(base::BindRepeating(
      [](aura::Window* root, base::TimeTicks ts, bool* did_outer,
         bool* did_inner, const ui::TouchEvent& event) {
        if (!*did_outer && event.type() == ui::EventType::kTouchPressed &&
            (event.flags() & ui::EF_TOUCH_ACCESSIBILITY)) {
          *did_outer = true;
          DispatchTouch(root, ui::EventType::kTouchMoved, gfx::Point(12, 12),
                        ts, /*touch_id=*/5);
          return;
        }
        if (!*did_inner && event.type() == ui::EventType::kTouchMoved &&
            event.pointer_details().id == 5) {
          *did_inner = true;
          Shell::Get()->accessibility_controller()->SetSpokenFeedbackEnabled(
              false, A11Y_NOTIFICATION_NONE);
        }
      },
      root_window, explore_time + base::Milliseconds(15), &outer_triggered,
      &inner_disabled));
  root_window->AddPreTargetHandler(&handler);
  const base::ScopedClosureRunner remove_handler(base::BindOnce(
      [](aura::Window* root, ui::EventHandler* event_handler) {
        root->RemovePreTargetHandler(event_handler);
      },
      root_window, &handler));

  const base::TimeTicks release_time = explore_time + base::Milliseconds(20);
  const ui::EventDispatchDetails release_details =
      DispatchTouch(root_window, ui::EventType::kTouchReleased,
                    overlay.tap_point, release_time);
  EXPECT_FALSE(release_details.dispatcher_destroyed);
  EXPECT_TRUE(release_details.event_discarded);
  EXPECT_TRUE(outer_triggered);
  EXPECT_TRUE(inner_disabled);
  EXPECT_EQ(1, click_count);
  EXPECT_FALSE(
      Shell::Get()->accessibility_controller()->spoken_feedback().enabled());

  // Confirm teardown ran once the outermost RewriteEvent unwound.
  const base::TimeTicks next_tap_time = release_time + base::Milliseconds(500);
  const ui::EventDispatchDetails next_press =
      DispatchTouch(root_window, ui::EventType::kTouchPressed,
                    overlay.tap_point, next_tap_time);
  const ui::EventDispatchDetails next_release =
      DispatchTouch(root_window, ui::EventType::kTouchReleased,
                    overlay.tap_point, next_tap_time + base::Milliseconds(10));
  EXPECT_FALSE(next_press.event_discarded);
  EXPECT_FALSE(next_release.event_discarded);
  EXPECT_EQ(2, click_count);
}

// Verifies that re-enabling Spoken Feedback before RewriteEvent unwinds keeps
// TouchExplorationController active when the deferred state update runs.
TEST_F(TouchExplorationManagerTest,
       ReenablingSpokenFeedbackDuringRewriteEventKeepsControllerActive) {
  int click_count = 0;
  ActionOverlay overlay;
  ASSERT_NO_FATAL_FAILURE(SetUpKeyboardActionOverlay(
      overlay,
      base::BindRepeating(
          [](int* clicks) {
            ++(*clicks);
            AccessibilityController* a11y =
                Shell::Get()->accessibility_controller();
            a11y->SetSpokenFeedbackEnabled(false, A11Y_NOTIFICATION_NONE);
            a11y->SetSpokenFeedbackEnabled(true, A11Y_NOTIFICATION_NONE);
          },
          &click_count)));

  aura::Window* root_window = Shell::GetPrimaryRootWindow();
  Shell::GetPrimaryRootWindowController()->SetTouchAccessibilityAnchorPoint(
      overlay.tap_point);

  const base::TimeTicks start_time = ui::EventTimeForNow();
  EXPECT_FALSE(DispatchTouch(root_window, ui::EventType::kTouchPressed,
                             overlay.tap_point, start_time)
                   .dispatcher_destroyed);
  const base::TimeTicks release_time = start_time + base::Milliseconds(10);
  const ui::EventDispatchDetails release_details =
      DispatchTouch(root_window, ui::EventType::kTouchReleased,
                    overlay.tap_point, release_time);
  EXPECT_FALSE(release_details.dispatcher_destroyed);
  EXPECT_TRUE(release_details.event_discarded);
  EXPECT_EQ(1, click_count);
  EXPECT_TRUE(
      Shell::Get()->accessibility_controller()->spoken_feedback().enabled());

  // TouchExplorationController must remain alive and keep rewriting touches.
  const base::TimeTicks next_time = release_time + base::Milliseconds(500);
  const ui::EventDispatchDetails next_press = DispatchTouch(
      root_window, ui::EventType::kTouchPressed, gfx::Point(10, 10), next_time);
  EXPECT_TRUE(next_press.event_discarded);
}

}  // namespace ash
