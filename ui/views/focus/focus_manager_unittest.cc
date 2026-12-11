// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/focus/focus_manager.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/icu_test_util.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/test_accelerator_target.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/accessible_pane_view.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/buildflags.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/focus/focus_manager_delegate.h"
#include "ui/views/focus/focus_manager_factory.h"
#include "ui/views/focus/native_view_focus_manager.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/test/focus_manager_test.h"
#include "ui/views/test/native_widget_factory.h"
#include "ui/views/test/test_platform_native_widget.h"
#include "ui/views/test/test_views.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/frame_view.h"
#include "ui/views/window/non_client_view.h"

#if defined(USE_AURA)
#include "base/test/scoped_feature_list.h"
#include "ui/aura/client/focus_client.h"
#include "ui/aura/scoped_keyboard_hook.h"
#include "ui/aura/window.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/event_sink.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/views/widget/native_widget_aura.h"
#endif  // USE_AURA

#if BUILDFLAG(IS_MAC)
#include "ui/base/test/scoped_fake_full_keyboard_access.h"
#endif  // BUILDFLAG(IS_MAC)

namespace views {

enum FocusTestEventType { ON_FOCUS = 0, ON_BLUR };

struct FocusTestEvent {
  FocusTestEventType type;
  int view_id;
  FocusManager::FocusChangeReason focus_change_reason;
};

class FocusTestEventList : public base::RefCounted<FocusTestEventList> {
 public:
  std::vector<FocusTestEvent> vec;

 private:
  friend class base::RefCounted<FocusTestEventList>;
  ~FocusTestEventList() = default;
};

class SimpleTestView : public View {
  METADATA_HEADER(SimpleTestView, View)

 public:
  SimpleTestView(scoped_refptr<FocusTestEventList> event_list, int view_id)
      : event_list_(std::move(event_list)) {
    SetFocusBehavior(FocusBehavior::ALWAYS);
    set_suppress_default_focus_handling();
    SetID(view_id);
  }

  SimpleTestView(const SimpleTestView&) = delete;
  SimpleTestView& operator=(const SimpleTestView&) = delete;
  ~SimpleTestView() override = default;

  bool had_focus_in_removed_from_widget() const {
    return had_focus_in_removed_from_widget_;
  }
  bool blurred_before_removed_from_widget() const {
    return blurred_before_removed_from_widget_;
  }

  // View:
  void OnFocus() override {
    event_list_->vec.push_back({
        ON_FOCUS,
        GetID(),
        GetFocusManager()->focus_change_reason(),
    });
  }

  void OnBlur() override {
    event_list_->vec.push_back({
        ON_BLUR,
        GetID(),
        GetFocusManager()->focus_change_reason(),
    });
  }

  void RemovedFromWidget() override {
    had_focus_in_removed_from_widget_ = HasFocus();
    blurred_before_removed_from_widget_ =
        !event_list_->vec.empty() && event_list_->vec.back().type == ON_BLUR;
  }

 private:
  const scoped_refptr<FocusTestEventList> event_list_;
  bool had_focus_in_removed_from_widget_ = false;
  bool blurred_before_removed_from_widget_ = false;
};

BEGIN_METADATA(SimpleTestView)
END_METADATA

// Tests that the appropriate Focus related methods are called when a View
// gets/loses focus.
TEST_F(FocusManagerTest, ViewFocusCallbacks) {
  auto event_list = base::MakeRefCounted<FocusTestEventList>();
  const int kView1ID = 1;
  const int kView2ID = 2;
  SimpleTestView* view1 = new SimpleTestView(event_list, kView1ID);
  SimpleTestView* view2 = new SimpleTestView(event_list, kView2ID);
  GetContentsView()->AddChildViewRaw(view1);
  GetContentsView()->AddChildViewRaw(view2);

  view1->RequestFocus();
  ASSERT_EQ(1u, event_list->vec.size());
  EXPECT_EQ(ON_FOCUS, event_list->vec[0].type);
  EXPECT_EQ(kView1ID, event_list->vec[0].view_id);
  EXPECT_EQ(FocusChangeReason::kDirectFocusChange,
            event_list->vec[0].focus_change_reason);

  event_list->vec.clear();
  view2->RequestFocus();
  ASSERT_EQ(2u, event_list->vec.size());
  EXPECT_EQ(ON_BLUR, event_list->vec[0].type);
  EXPECT_EQ(kView1ID, event_list->vec[0].view_id);
  EXPECT_EQ(ON_FOCUS, event_list->vec[1].type);
  EXPECT_EQ(kView2ID, event_list->vec[1].view_id);
  EXPECT_EQ(FocusChangeReason::kDirectFocusChange,
            event_list->vec[0].focus_change_reason);
  EXPECT_EQ(FocusChangeReason::kDirectFocusChange,
            event_list->vec[1].focus_change_reason);

  event_list->vec.clear();
  GetFocusManager()->ClearFocus();
  ASSERT_EQ(1u, event_list->vec.size());
  EXPECT_EQ(ON_BLUR, event_list->vec[0].type);
  EXPECT_EQ(kView2ID, event_list->vec[0].view_id);
  EXPECT_EQ(FocusChangeReason::kDirectFocusChange,
            event_list->vec[0].focus_change_reason);
}

TEST_F(FocusManagerTest, FocusChangeListener) {
  View* view1 = new View();
  view1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  View* view2 = new View();
  view2->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  GetContentsView()->AddChildViewRaw(view1);
  GetContentsView()->AddChildViewRaw(view2);

  TestFocusChangeListener listener;
  EXPECT_FALSE(GetFocusManager()->HasFocusChangeListener(&listener));
  AddFocusChangeListener(&listener);
  EXPECT_TRUE(GetFocusManager()->HasFocusChangeListener(&listener));

  // Required for VS2010:
  // http://connect.microsoft.com/VisualStudio/feedback/details/520043/error-converting-from-null-to-a-pointer-type-in-std-pair
  views::View* null_view = nullptr;

  view1->RequestFocus();
  ASSERT_EQ(1u, listener.focus_changes().size());
  EXPECT_TRUE(listener.focus_changes()[0] == ViewPair(null_view, view1));
  listener.ClearFocusChanges();

  view2->RequestFocus();
  ASSERT_EQ(1u, listener.focus_changes().size());
  EXPECT_TRUE(listener.focus_changes()[0] == ViewPair(view1, view2));
  listener.ClearFocusChanges();

  GetFocusManager()->ClearFocus();
  ASSERT_EQ(1u, listener.focus_changes().size());
  EXPECT_TRUE(listener.focus_changes()[0] == ViewPair(view2, null_view));

  RemoveFocusChangeListener(&listener);
  EXPECT_FALSE(GetFocusManager()->HasFocusChangeListener(&listener));
}

namespace {

class DestructiveView : public View {
  METADATA_HEADER(DestructiveView, View)
 public:
  explicit DestructiveView(View* view_to_delete) {
    SetFocusBehavior(FocusBehavior::ALWAYS);
    tracker_.SetView(view_to_delete);
  }

  void OnFocus() override {
    if (View* v = tracker_.view()) {
      v->parent()->RemoveChildViewT(v);
    }
    View::OnFocus();
  }

 private:
  ViewTracker tracker_;
};

BEGIN_METADATA(DestructiveView)
END_METADATA

class DidChangeFocusListener : public FocusChangeListener {
 public:
  void OnWillChangeFocus(View* focused_before, View* focused_now) override {}
  void OnDidChangeFocus(View* focused_before, View* focused_now) override {
    focus_changes_.emplace_back(focused_before, focused_now);
  }
  void OnKeyboardAccessibleChanged(bool keyboard_accessible) override {
    keyboard_accessible_changes_.push_back(keyboard_accessible);
  }

  const std::vector<ViewPair>& focus_changes() const { return focus_changes_; }
  void ClearFocusChanges() { focus_changes_.clear(); }

  const std::vector<bool>& keyboard_accessible_changes() const {
    return keyboard_accessible_changes_;
  }

 private:
  std::vector<ViewPair> focus_changes_;
  std::vector<bool> keyboard_accessible_changes_;
};

}  // namespace

TEST_F(FocusManagerTest, FocusChangeWithSynchronousDestruction) {
  auto view1_ptr = std::make_unique<View>();
  view1_ptr->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  View* view1 = GetContentsView()->AddChildView(std::move(view1_ptr));

  DestructiveView* view2 =
      GetContentsView()->AddChildView(std::make_unique<DestructiveView>(view1));

  DidChangeFocusListener listener;
  AddFocusChangeListener(&listener);

  view1->RequestFocus();
  ASSERT_EQ(1u, listener.focus_changes().size());
  EXPECT_EQ(nullptr, listener.focus_changes()[0].first);
  EXPECT_EQ(view1, listener.focus_changes()[0].second);
  listener.ClearFocusChanges();

  // This will trigger view2->OnFocus() which will synchronously delete view1.
  view2->RequestFocus();
  ASSERT_EQ(1u, listener.focus_changes().size());
  // Since view1 was synchronously destroyed, the old focused view should be
  // nullptr.
  EXPECT_EQ(nullptr, listener.focus_changes()[0].first);
  EXPECT_EQ(view2, listener.focus_changes()[0].second);
  listener.ClearFocusChanges();

  RemoveFocusChangeListener(&listener);
}

TEST_F(FocusManagerTest, NativeViewFocusChangeListener) {
  // First, ensure the simulator is aware of the Widget created in SetUp() being
  // currently active.
  test::WidgetTest::SimulateNativeActivate(GetWidget());

  TestNativeViewFocusChangeListener widget_listener;
  AddNativeViewFocusChangeListener(&widget_listener);

  Widget::InitParams params1 = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params1.bounds = gfx::Rect(10, 10, 100, 100);
  params1.parent = GetWidget()->GetNativeView();
  auto widget1 = std::make_unique<Widget>();
  widget1->Init(std::move(params1));
  widget1->Show();

  Widget::InitParams params2 = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params2.bounds = gfx::Rect(10, 10, 100, 100);
  params2.parent = GetWidget()->GetNativeView();
  auto widget2 = std::make_unique<Widget>();
  widget2->Init(std::move(params2));
  widget2->Show();

  widget_listener.ClearFocusChanges();
  gfx::NativeView native_view1 = widget1->GetNativeView();
  test::WidgetTest::SimulateNativeActivate(widget1.get());
  ASSERT_EQ(2u, widget_listener.focus_changes().size());
  EXPECT_EQ(gfx::NativeView(), widget_listener.focus_changes()[0]);
  EXPECT_EQ(native_view1, widget_listener.focus_changes()[1]);

  widget_listener.ClearFocusChanges();
  gfx::NativeView native_view2 = widget2->GetNativeView();
  test::WidgetTest::SimulateNativeActivate(widget2.get());
  ASSERT_EQ(2u, widget_listener.focus_changes().size());
  EXPECT_EQ(gfx::NativeView(), widget_listener.focus_changes()[0]);
  EXPECT_EQ(native_view2, widget_listener.focus_changes()[1]);

  RemoveNativeViewFocusChangeListener(&widget_listener);
}

TEST_F(FocusManagerTest, CallsNormalAcceleratorTarget) {
  FocusManager* focus_manager = GetFocusManager();
  ui::Accelerator return_accelerator(ui::VKEY_RETURN, ui::EF_NONE);
  ui::Accelerator escape_accelerator(ui::VKEY_ESCAPE, ui::EF_NONE);

  ui::TestAcceleratorTarget return_target(true);
  ui::TestAcceleratorTarget escape_target(true);
  EXPECT_EQ(return_target.accelerator_count(), 0);
  EXPECT_EQ(escape_target.accelerator_count(), 0);

  // Register targets.
  focus_manager->RegisterAccelerator(return_accelerator,
                                     ui::AcceleratorManager::kNormalPriority,
                                     &return_target);
  focus_manager->RegisterAccelerator(escape_accelerator,
                                     ui::AcceleratorManager::kNormalPriority,
                                     &escape_target);

  // Hitting the return key.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(return_target.accelerator_count(), 1);
  EXPECT_EQ(escape_target.accelerator_count(), 0);

  // Hitting the escape key.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(escape_accelerator));
  EXPECT_EQ(return_target.accelerator_count(), 1);
  EXPECT_EQ(escape_target.accelerator_count(), 1);

  // Register another target for the return key.
  ui::TestAcceleratorTarget return_target2(true);
  EXPECT_EQ(return_target2.accelerator_count(), 0);
  focus_manager->RegisterAccelerator(return_accelerator,
                                     ui::AcceleratorManager::kNormalPriority,
                                     &return_target2);

  // Hitting the return key; return_target2 has the priority.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(return_target.accelerator_count(), 1);
  EXPECT_EQ(return_target2.accelerator_count(), 1);

  // Register a target that does not process the accelerator event.
  ui::TestAcceleratorTarget return_target3(false);
  EXPECT_EQ(return_target3.accelerator_count(), 0);
  focus_manager->RegisterAccelerator(return_accelerator,
                                     ui::AcceleratorManager::kNormalPriority,
                                     &return_target3);
  // Hitting the return key.
  // Since the event handler of return_target3 returns false, return_target2
  // should be called too.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(return_target.accelerator_count(), 1);
  EXPECT_EQ(return_target2.accelerator_count(), 2);
  EXPECT_EQ(return_target3.accelerator_count(), 1);

  // Unregister return_target2.
  focus_manager->UnregisterAccelerator(return_accelerator, &return_target2);

  // Hitting the return key. return_target3 and return_target should be called.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(return_target.accelerator_count(), 2);
  EXPECT_EQ(return_target2.accelerator_count(), 2);
  EXPECT_EQ(return_target3.accelerator_count(), 2);

  // Unregister targets.
  focus_manager->UnregisterAccelerator(return_accelerator, &return_target);
  focus_manager->UnregisterAccelerator(return_accelerator, &return_target3);
  focus_manager->UnregisterAccelerator(escape_accelerator, &escape_target);

  // Hitting the return key and the escape key. Nothing should happen.
  EXPECT_FALSE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(return_target.accelerator_count(), 2);
  EXPECT_EQ(return_target2.accelerator_count(), 2);
  EXPECT_EQ(return_target3.accelerator_count(), 2);
  EXPECT_FALSE(focus_manager->ProcessAccelerator(escape_accelerator));
  EXPECT_EQ(escape_target.accelerator_count(), 1);
}

TEST_F(FocusManagerTest, HighPriorityHandlers) {
  FocusManager* focus_manager = GetFocusManager();
  ui::Accelerator escape_accelerator(ui::VKEY_ESCAPE, ui::EF_NONE);

  ui::TestAcceleratorTarget escape_target_high(true);
  ui::TestAcceleratorTarget escape_target_normal(true);
  EXPECT_EQ(escape_target_high.accelerator_count(), 0);
  EXPECT_EQ(escape_target_normal.accelerator_count(), 0);
  EXPECT_FALSE(focus_manager->HasPriorityHandler(escape_accelerator));

  // Register high priority target.
  focus_manager->RegisterAccelerator(escape_accelerator,
                                     ui::AcceleratorManager::kHighPriority,
                                     &escape_target_high);
  EXPECT_TRUE(focus_manager->HasPriorityHandler(escape_accelerator));

  // Hit the escape key.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(escape_accelerator));
  EXPECT_EQ(escape_target_high.accelerator_count(), 1);
  EXPECT_EQ(escape_target_normal.accelerator_count(), 0);

  // Add a normal priority target and make sure it doesn't see the key.
  focus_manager->RegisterAccelerator(escape_accelerator,
                                     ui::AcceleratorManager::kNormalPriority,
                                     &escape_target_normal);

  // Checks if the correct target is registered (same as before, the high
  // priority one).
  EXPECT_TRUE(focus_manager->HasPriorityHandler(escape_accelerator));

  // Hit the escape key.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(escape_accelerator));
  EXPECT_EQ(escape_target_high.accelerator_count(), 2);
  EXPECT_EQ(escape_target_normal.accelerator_count(), 0);

  // Unregister the high priority accelerator.
  focus_manager->UnregisterAccelerator(escape_accelerator, &escape_target_high);
  EXPECT_FALSE(focus_manager->HasPriorityHandler(escape_accelerator));

  // Hit the escape key.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(escape_accelerator));
  EXPECT_EQ(escape_target_high.accelerator_count(), 2);
  EXPECT_EQ(escape_target_normal.accelerator_count(), 1);

  // Add the high priority target back and make sure it starts seeing the key.
  focus_manager->RegisterAccelerator(escape_accelerator,
                                     ui::AcceleratorManager::kHighPriority,
                                     &escape_target_high);
  EXPECT_TRUE(focus_manager->HasPriorityHandler(escape_accelerator));

  // Hit the escape key.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(escape_accelerator));
  EXPECT_EQ(escape_target_high.accelerator_count(), 3);
  EXPECT_EQ(escape_target_normal.accelerator_count(), 1);

  // Unregister the normal priority accelerator.
  focus_manager->UnregisterAccelerator(escape_accelerator,
                                       &escape_target_normal);
  EXPECT_TRUE(focus_manager->HasPriorityHandler(escape_accelerator));

  // Hit the escape key.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(escape_accelerator));
  EXPECT_EQ(escape_target_high.accelerator_count(), 4);
  EXPECT_EQ(escape_target_normal.accelerator_count(), 1);

  // Unregister the high priority accelerator.
  focus_manager->UnregisterAccelerator(escape_accelerator, &escape_target_high);
  EXPECT_FALSE(focus_manager->HasPriorityHandler(escape_accelerator));

  // Hit the escape key (no change, no targets registered).
  EXPECT_FALSE(focus_manager->ProcessAccelerator(escape_accelerator));
  EXPECT_EQ(escape_target_high.accelerator_count(), 4);
  EXPECT_EQ(escape_target_normal.accelerator_count(), 1);
}

TEST_F(FocusManagerTest, CallsEnabledAcceleratorTargetsOnly) {
  FocusManager* focus_manager = GetFocusManager();
  ui::Accelerator return_accelerator(ui::VKEY_RETURN, ui::EF_NONE);

  ui::TestAcceleratorTarget return_target1(true);
  ui::TestAcceleratorTarget return_target2(true);

  focus_manager->RegisterAccelerator(return_accelerator,
                                     ui::AcceleratorManager::kNormalPriority,
                                     &return_target1);
  focus_manager->RegisterAccelerator(return_accelerator,
                                     ui::AcceleratorManager::kNormalPriority,
                                     &return_target2);
  EXPECT_TRUE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(0, return_target1.accelerator_count());
  EXPECT_EQ(1, return_target2.accelerator_count());

  // If CanHandleAccelerators() return false, FocusManager shouldn't call
  // AcceleratorPressed().
  return_target2.set_can_handle_accelerators(false);
  EXPECT_TRUE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(1, return_target1.accelerator_count());
  EXPECT_EQ(1, return_target2.accelerator_count());

  // If no accelerator targets are enabled, ProcessAccelerator() should fail.
  return_target1.set_can_handle_accelerators(false);
  EXPECT_FALSE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(1, return_target1.accelerator_count());
  EXPECT_EQ(1, return_target2.accelerator_count());

  // Enabling the target again causes the accelerators to be processed again.
  return_target1.set_can_handle_accelerators(true);
  return_target2.set_can_handle_accelerators(true);
  EXPECT_TRUE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(1, return_target1.accelerator_count());
  EXPECT_EQ(2, return_target2.accelerator_count());
}

// Unregisters itself when its accelerator is invoked.
class SelfUnregisteringAcceleratorTarget : public ui::TestAcceleratorTarget {
 public:
  SelfUnregisteringAcceleratorTarget(const ui::Accelerator& accelerator,
                                     FocusManager* focus_manager)
      : accelerator_(accelerator), focus_manager_(focus_manager) {}

  SelfUnregisteringAcceleratorTarget(
      const SelfUnregisteringAcceleratorTarget&) = delete;
  SelfUnregisteringAcceleratorTarget& operator=(
      const SelfUnregisteringAcceleratorTarget&) = delete;

  // ui::TestAcceleratorTarget:
  bool AcceleratorPressed(const ui::Accelerator& accelerator) override {
    focus_manager_->UnregisterAccelerator(accelerator, this);
    return ui::TestAcceleratorTarget::AcceleratorPressed(accelerator);
  }

 private:
  ui::Accelerator accelerator_;
  raw_ptr<FocusManager> focus_manager_;
};

TEST_F(FocusManagerTest, CallsSelfDeletingAcceleratorTarget) {
  FocusManager* focus_manager = GetFocusManager();
  ui::Accelerator return_accelerator(ui::VKEY_RETURN, ui::EF_NONE);
  SelfUnregisteringAcceleratorTarget target(return_accelerator, focus_manager);
  EXPECT_EQ(target.accelerator_count(), 0);

  // Register the target.
  focus_manager->RegisterAccelerator(
      return_accelerator, ui::AcceleratorManager::kNormalPriority, &target);

  // Hitting the return key. The target will be unregistered.
  EXPECT_TRUE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(target.accelerator_count(), 1);

  // Hitting the return key again; nothing should happen.
  EXPECT_FALSE(focus_manager->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(target.accelerator_count(), 1);
}

TEST_F(FocusManagerTest, SuspendAccelerators) {
  const ui::KeyEvent event(ui::EventType::kKeyPressed, ui::VKEY_RETURN,
                           ui::EF_NONE);
  ui::Accelerator accelerator(event.key_code(), event.flags());
  ui::TestAcceleratorTarget target(true);
  FocusManager* focus_manager = GetFocusManager();
  focus_manager->RegisterAccelerator(
      accelerator, ui::AcceleratorManager::kNormalPriority, &target);

  focus_manager->set_shortcut_handling_suspended(true);
  EXPECT_TRUE(focus_manager->OnKeyEvent(event));
  EXPECT_EQ(0, target.accelerator_count());

  focus_manager->set_shortcut_handling_suspended(false);
  EXPECT_FALSE(focus_manager->OnKeyEvent(event));
  EXPECT_EQ(1, target.accelerator_count());
}

namespace {

class FocusInAboutToRequestFocusFromTabTraversalView : public View {
  METADATA_HEADER(FocusInAboutToRequestFocusFromTabTraversalView, View)

 public:
  FocusInAboutToRequestFocusFromTabTraversalView() = default;

  FocusInAboutToRequestFocusFromTabTraversalView(
      const FocusInAboutToRequestFocusFromTabTraversalView&) = delete;
  FocusInAboutToRequestFocusFromTabTraversalView& operator=(
      const FocusInAboutToRequestFocusFromTabTraversalView&) = delete;

  void set_view_to_focus(View* view) { view_to_focus_ = view; }

  void AboutToRequestFocusFromTabTraversal(bool reverse) override {
    view_to_focus_->RequestFocus();
  }

 private:
  raw_ptr<views::View> view_to_focus_ = nullptr;
};

BEGIN_METADATA(FocusInAboutToRequestFocusFromTabTraversalView)
END_METADATA

}  // namespace

// Verifies a focus change done during a call to
// AboutToRequestFocusFromTabTraversal() is honored.
TEST_F(FocusManagerTest, FocusInAboutToRequestFocusFromTabTraversal) {
  // Create 3 views.
  views::View* v1 = new View;
  v1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  GetContentsView()->AddChildViewRaw(v1);

  FocusInAboutToRequestFocusFromTabTraversalView* v2 =
      new FocusInAboutToRequestFocusFromTabTraversalView;
  v2->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  v2->set_view_to_focus(v1);
  GetContentsView()->AddChildViewRaw(v2);

  views::View* v3 = new View;
  v3->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  GetContentsView()->AddChildViewRaw(v3);

  // Focus the third view and advances to the second. The second view's
  // implementation of AboutToRequestFocusFromTabTraversal() focuses the first.
  v3->RequestFocus();
  GetWidget()->GetFocusManager()->AdvanceFocus(true);
  EXPECT_TRUE(v1->HasFocus());

  v2->set_view_to_focus(nullptr);
}

TEST_F(FocusManagerTest, RotateFocus) {
  views::AccessiblePaneView* pane1 = new AccessiblePaneView();
  GetContentsView()->AddChildViewRaw(pane1);

  views::View* v1 = new View;
  v1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  pane1->AddChildViewRaw(v1);

  views::View* v2 = new View;
  v2->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  pane1->AddChildViewRaw(v2);

  views::AccessiblePaneView* pane2 = new AccessiblePaneView();
  GetContentsView()->AddChildViewRaw(pane2);

  views::View* v3 = new View;
  v3->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  pane2->AddChildViewRaw(v3);

  views::View* v4 = new View;
  v4->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  pane2->AddChildViewRaw(v4);

  views::View::Views panes;
  panes.push_back(pane1);
  panes.push_back(pane2);
  SetAccessiblePanes(panes);

  FocusManager* focus_manager = GetWidget()->GetFocusManager();

  // Advance forwards. Focus should stay trapped within each pane.
  using Direction = FocusManager::Direction;
  using FocusCycleWrapping = FocusManager::FocusCycleWrapping;
  EXPECT_TRUE(focus_manager->RotatePaneFocus(Direction::kForward,
                                             FocusCycleWrapping::kEnabled));
  EXPECT_EQ(v1, focus_manager->GetFocusedView());
  focus_manager->AdvanceFocus(false);
  EXPECT_EQ(v2, focus_manager->GetFocusedView());
  focus_manager->AdvanceFocus(false);
  EXPECT_EQ(v1, focus_manager->GetFocusedView());

  EXPECT_TRUE(focus_manager->RotatePaneFocus(Direction::kForward,
                                             FocusCycleWrapping::kEnabled));
  EXPECT_EQ(v3, focus_manager->GetFocusedView());
  focus_manager->AdvanceFocus(false);
  EXPECT_EQ(v4, focus_manager->GetFocusedView());
  focus_manager->AdvanceFocus(false);
  EXPECT_EQ(v3, focus_manager->GetFocusedView());
}

// Verifies that focus traversal wraps to the first view in a radio button group
// when the last view is focused. It skips the view that is not part of the
// radio button group.
TEST_F(FocusManagerTest, RadioButtonGroupTraversalWrapsToFirstView) {
  FocusManager* focus_manager = GetFocusManager();

  // Create a radio button group ID.
  const int kRadioGroupID = 1;

  // Create 2 nested views.
  views::View* grandparent_view = new View;
  views::View* parent_view = new View;
  grandparent_view->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  parent_view->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  GetContentsView()->AddChildViewRaw(grandparent_view);
  grandparent_view->AddChildViewRaw(parent_view);
  grandparent_view->SetOwnedGroup(kRadioGroupID);

  // Create 3 radio buttons in a radio button group.
  auto* radio1 = parent_view->AddChildView(
      std::make_unique<RadioButton>(u"Option 1", kRadioGroupID));
  radio1->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  auto* radio2 = parent_view->AddChildView(
      std::make_unique<RadioButton>(u"Option 2", kRadioGroupID));
  radio2->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  auto* radio3 = parent_view->AddChildView(
      std::make_unique<RadioButton>(u"Option 3", kRadioGroupID));
  radio3->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // This view is not in the radio button group.
  auto* other_view = GetContentsView()->AddChildView(std::make_unique<View>());
  other_view->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // Focus the first radio button.
  radio1->RequestFocus();
  EXPECT_EQ(radio1, focus_manager->GetFocusedView());

  const ui::KeyEvent down_key(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                              ui::EF_NONE);
  focus_manager->OnKeyEvent(down_key);
  EXPECT_EQ(radio2, focus_manager->GetFocusedView());

  focus_manager->OnKeyEvent(down_key);
  EXPECT_EQ(radio3, focus_manager->GetFocusedView());

  // Focus should wrap within the group and not go to other_view.
  focus_manager->OnKeyEvent(down_key);
  EXPECT_EQ(radio1, focus_manager->GetFocusedView());

  const ui::KeyEvent up_key(ui::EventType::kKeyPressed, ui::VKEY_UP,
                            ui::EF_NONE);
  focus_manager->OnKeyEvent(up_key);

  EXPECT_EQ(radio3, focus_manager->GetFocusedView());
}

// Verifies that group traversal algorithm assumes that the direct parent of the
// currently focused view is the group owner when the owner is not explicitly
// set. In this case the group traversal won't visit the third radio button
// because it's not the direct sibling of the other buttons of the same group.
TEST_F(FocusManagerTest, RadioButtonGroupOwnerUndefined) {
  FocusManager* focus_manager = GetFocusManager();

  // Create a radio button group ID.
  const int kRadioGroupID = 1;

  // Create 2 nested views.
  views::View* grandparent_view = new View;
  views::View* parent_view = new View;
  grandparent_view->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  parent_view->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  GetContentsView()->AddChildViewRaw(grandparent_view);
  grandparent_view->AddChildViewRaw(parent_view);

  // Create 3 radio buttons in a radio button group.
  auto* radio1 = parent_view->AddChildView(
      std::make_unique<RadioButton>(u"Option 1", kRadioGroupID));
  radio1->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  auto* radio2 = parent_view->AddChildView(
      std::make_unique<RadioButton>(u"Option 2", kRadioGroupID));
  radio2->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  auto* radio3 = grandparent_view->AddChildView(
      std::make_unique<RadioButton>(u"Option 3", kRadioGroupID));
  radio3->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // Focus the first radio button.
  radio1->RequestFocus();
  EXPECT_EQ(radio1, focus_manager->GetFocusedView());

  const ui::KeyEvent down_key(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                              ui::EF_NONE);
  focus_manager->OnKeyEvent(down_key);
  EXPECT_EQ(radio2, focus_manager->GetFocusedView());

  // Focus should wrap within the group and not go to radio3.
  focus_manager->OnKeyEvent(down_key);
  EXPECT_EQ(radio1, focus_manager->GetFocusedView());
}

// Verifies that when arrow key traversal is enabled for the widget, pressing
// arrow keys on a grouped view (like a radio button) still navigates within the
// group, rather than traversing to other controls.
TEST_F(FocusManagerTest,
       RadioButtonGroupTraversalWithArrowKeyTraversalEnabled) {
  FocusManager* focus_manager = GetFocusManager();
  GetWidget()->widget_delegate()->SetEnableArrowKeyTraversal(true);

  // Create a radio button group ID.
  const int kRadioGroupID = 1;

  // Create a parent view.
  views::View* parent_view =
      GetContentsView()->AddChildView(std::make_unique<views::View>());
  parent_view->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // Create 3 radio buttons in a radio button group.
  auto* radio1 = parent_view->AddChildView(
      std::make_unique<RadioButton>(u"Option 1", kRadioGroupID));
  radio1->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  auto* radio2 = parent_view->AddChildView(
      std::make_unique<RadioButton>(u"Option 2", kRadioGroupID));
  radio2->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  auto* radio3 = parent_view->AddChildView(
      std::make_unique<RadioButton>(u"Option 3", kRadioGroupID));
  radio3->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // This view is not in the radio button group.
  auto* other_view = GetContentsView()->AddChildView(std::make_unique<View>());
  other_view->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // Focus the first radio button.
  radio1->RequestFocus();
  EXPECT_EQ(radio1, focus_manager->GetFocusedView());

  const ui::KeyEvent down_key(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                              ui::EF_NONE);
  focus_manager->OnKeyEvent(down_key);
  EXPECT_EQ(radio2, focus_manager->GetFocusedView());

  focus_manager->OnKeyEvent(down_key);
  EXPECT_EQ(radio3, focus_manager->GetFocusedView());

  // Focus should wrap within the group and not go to other_view.
  focus_manager->OnKeyEvent(down_key);
  EXPECT_EQ(radio1, focus_manager->GetFocusedView());
}

// Verifies the stored focus view tracks the focused view.
TEST_F(FocusManagerTest, ImplicitlyStoresFocus) {
  views::View* v1 = new View;
  v1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  GetContentsView()->AddChildViewRaw(v1);

  views::View* v2 = new View;
  v2->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  GetContentsView()->AddChildViewRaw(v2);

  // Verify a focus request on |v1| implicitly updates the stored focus view.
  v1->RequestFocus();
  EXPECT_TRUE(v1->HasFocus());
  EXPECT_EQ(v1, GetWidget()->GetFocusManager()->GetStoredFocusView());

  // Verify a focus request on |v2| implicitly updates the stored focus view.
  v2->RequestFocus();
  EXPECT_TRUE(v2->HasFocus());
  EXPECT_EQ(v2, GetWidget()->GetFocusManager()->GetStoredFocusView());
}

namespace {

class FocusManagerArrowKeyTraversalTest
    : public FocusManagerTest,
      public testing::WithParamInterface<bool> {
 public:
  FocusManagerArrowKeyTraversalTest() = default;
  FocusManagerArrowKeyTraversalTest(const FocusManagerArrowKeyTraversalTest&) =
      delete;
  FocusManagerArrowKeyTraversalTest& operator=(
      const FocusManagerArrowKeyTraversalTest&) = delete;
  ~FocusManagerArrowKeyTraversalTest() override = default;

  // FocusManagerTest overrides:
  void SetUp() override {
    if (testing::UnitTest::GetInstance()->current_test_info()->value_param()) {
      is_rtl_ = GetParam();
      if (is_rtl_) {
        locale_override_.emplace(base::i18n::GetKnownLanguageTag("he"));
      }
    }

    FocusManagerTest::SetUp();
  }

  bool is_rtl_ = false;

 private:
  std::optional<base::i18n::ScopedDefaultIcuLocale> locale_override_;
};

// Instantiate the Boolean which is used to toggle RTL in
// the parameterized tests.
INSTANTIATE_TEST_SUITE_P(All,
                         FocusManagerArrowKeyTraversalTest,
                         testing::Bool());

}  // namespace

TEST_P(FocusManagerArrowKeyTraversalTest, ArrowKeyTraversal) {
  FocusManager* focus_manager = GetFocusManager();
  const ui::KeyEvent left_key(ui::EventType::kKeyPressed, ui::VKEY_LEFT,
                              ui::EF_NONE);
  const ui::KeyEvent right_key(ui::EventType::kKeyPressed, ui::VKEY_RIGHT,
                               ui::EF_NONE);
  const ui::KeyEvent up_key(ui::EventType::kKeyPressed, ui::VKEY_UP,
                            ui::EF_NONE);
  const ui::KeyEvent down_key(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                              ui::EF_NONE);

  std::vector<views::View*> v;
  for (size_t i = 0; i < 2; ++i) {
    views::View* view = new View;
    view->SetFocusBehavior(View::FocusBehavior::ALWAYS);
    GetContentsView()->AddChildViewRaw(view);
    v.push_back(view);
  }

  GetWidget()->widget_delegate()->SetEnableArrowKeyTraversal(false);

  v[0]->RequestFocus();
  focus_manager->OnKeyEvent(right_key);
  EXPECT_EQ(v[0], focus_manager->GetFocusedView());
  focus_manager->OnKeyEvent(left_key);
  EXPECT_EQ(v[0], focus_manager->GetFocusedView());
  focus_manager->OnKeyEvent(down_key);
  EXPECT_EQ(v[0], focus_manager->GetFocusedView());
  focus_manager->OnKeyEvent(up_key);
  EXPECT_EQ(v[0], focus_manager->GetFocusedView());

  // Turn on arrow key traversal.
  GetWidget()->widget_delegate()->SetEnableArrowKeyTraversal(true);
  v[0]->RequestFocus();
  focus_manager->OnKeyEvent(is_rtl_ ? left_key : right_key);
  EXPECT_EQ(v[1], focus_manager->GetFocusedView());
  focus_manager->OnKeyEvent(is_rtl_ ? right_key : left_key);
  EXPECT_EQ(v[0], focus_manager->GetFocusedView());
  focus_manager->OnKeyEvent(down_key);
  EXPECT_EQ(v[1], focus_manager->GetFocusedView());
  focus_manager->OnKeyEvent(up_key);
  EXPECT_EQ(v[0], focus_manager->GetFocusedView());
}

TEST_F(FocusManagerTest, SkipViewsInArrowKeyTraversal) {
  FocusManager* focus_manager = GetFocusManager();

  // Test the focus on the views which are under same group.
  std::vector<views::View*> v;
  for (size_t i = 0; i < 5; ++i) {
    auto* view =
        GetContentsView()->AddChildView(std::make_unique<views::View>());
    view->SetGroup(12345);
    // Testing both kind of focuses (Always focusable and only accessibility
    // focusable).
    view->SetFocusBehavior((i == 0 || i == 4)
                               ? View::FocusBehavior::ALWAYS
                               : View::FocusBehavior::ACCESSIBLE_ONLY);
    v.push_back(view);
  }

  // Disable view at index 1, and hide view at index 3.
  v[1]->SetEnabled(false);
  v[3]->SetVisible(false);

  // Start with focusing on the first view which is always accessible.
  v[0]->RequestFocus();
  EXPECT_EQ(v[0], focus_manager->GetFocusedView());

  // Check that focus does not go to a disabled/hidden view.
  const ui::KeyEvent right_key(ui::EventType::kKeyPressed, ui::VKEY_RIGHT,
                               ui::EF_NONE);
  focus_manager->OnKeyEvent(right_key);
  EXPECT_EQ(v[2], focus_manager->GetFocusedView());

  focus_manager->OnKeyEvent(right_key);
  EXPECT_EQ(v[4], focus_manager->GetFocusedView());

  const ui::KeyEvent left_key(ui::EventType::kKeyPressed, ui::VKEY_LEFT,
                              ui::EF_NONE);
  focus_manager->OnKeyEvent(left_key);
  EXPECT_EQ(v[2], focus_manager->GetFocusedView());

  focus_manager->OnKeyEvent(left_key);
  EXPECT_EQ(v[0], focus_manager->GetFocusedView());

  // On making the views visible/enabled, the focus should start appearing.
  v[1]->SetEnabled(true);
  v[3]->SetVisible(true);

  focus_manager->OnKeyEvent(right_key);
  EXPECT_EQ(v[1], focus_manager->GetFocusedView());

  focus_manager->OnKeyEvent(right_key);
  EXPECT_EQ(v[2], focus_manager->GetFocusedView());

  focus_manager->OnKeyEvent(right_key);
  EXPECT_EQ(v[3], focus_manager->GetFocusedView());
}

TEST_F(FocusManagerTest, StoreFocusedView) {
  auto event_list = base::MakeRefCounted<FocusTestEventList>();
  const int kView1ID = 1;
  SimpleTestView* view = new SimpleTestView(event_list, kView1ID);

  // Add view to the view hierarchy and make it focusable.
  GetWidget()->GetRootView()->AddChildViewRaw(view);
  view->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  GetFocusManager()->SetFocusedView(view);
  GetFocusManager()->StoreFocusedView(false);
  EXPECT_EQ(nullptr, GetFocusManager()->GetFocusedView());
  EXPECT_TRUE(GetFocusManager()->RestoreFocusedView());
  EXPECT_EQ(view, GetFocusManager()->GetStoredFocusView());
  ASSERT_EQ(3u, event_list->vec.size());
  EXPECT_EQ(ON_FOCUS, event_list->vec[0].type);
  EXPECT_EQ(kView1ID, event_list->vec[0].view_id);
  EXPECT_EQ(FocusChangeReason::kDirectFocusChange,
            event_list->vec[0].focus_change_reason);
  EXPECT_EQ(ON_BLUR, event_list->vec[1].type);
  EXPECT_EQ(kView1ID, event_list->vec[1].view_id);
  EXPECT_EQ(FocusChangeReason::kDirectFocusChange,
            event_list->vec[1].focus_change_reason);
  EXPECT_EQ(ON_FOCUS, event_list->vec[2].type);
  EXPECT_EQ(kView1ID, event_list->vec[2].view_id);
  EXPECT_EQ(FocusChangeReason::kFocusRestore,
            event_list->vec[2].focus_change_reason);

  // Repeat with |true|.
  event_list->vec.clear();
  GetFocusManager()->SetFocusedView(view);
  GetFocusManager()->StoreFocusedView(true);
  EXPECT_EQ(nullptr, GetFocusManager()->GetFocusedView());
  EXPECT_TRUE(GetFocusManager()->RestoreFocusedView());
  EXPECT_EQ(view, GetFocusManager()->GetStoredFocusView());
  ASSERT_EQ(2u, event_list->vec.size());
  EXPECT_EQ(ON_BLUR, event_list->vec[0].type);
  EXPECT_EQ(kView1ID, event_list->vec[0].view_id);
  EXPECT_EQ(FocusChangeReason::kDirectFocusChange,
            event_list->vec[0].focus_change_reason);
  EXPECT_EQ(ON_FOCUS, event_list->vec[1].type);
  EXPECT_EQ(kView1ID, event_list->vec[1].view_id);
  EXPECT_EQ(FocusChangeReason::kFocusRestore,
            event_list->vec[1].focus_change_reason);

  // Necessary for clean teardown.
  GetFocusManager()->ClearFocus();
}

#if BUILDFLAG(IS_MAC)
// Test that the correct view is restored if full keyboard access is changed.
TEST_F(FocusManagerTest, StoreFocusedViewFullKeyboardAccess) {
  View* view1 = new View;
  View* view2 = new View;
  View* view3 = new View;

  // Make view1 focusable in accessibility mode, view2 not focusable and view3
  // always focusable.
  view1->SetFocusBehavior(View::FocusBehavior::ACCESSIBLE_ONLY);
  view2->SetFocusBehavior(View::FocusBehavior::NEVER);
  view3->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // Add views to the view hierarchy
  GetWidget()->GetRootView()->AddChildViewRaw(view1);
  GetWidget()->GetRootView()->AddChildViewRaw(view2);
  GetWidget()->GetRootView()->AddChildViewRaw(view3);

  view1->RequestFocus();
  EXPECT_EQ(view1, GetFocusManager()->GetFocusedView());
  GetFocusManager()->StoreFocusedView(true);
  EXPECT_EQ(nullptr, GetFocusManager()->GetFocusedView());

  // Turn off full keyboard access mode and restore focused view. Since view1 is
  // no longer focusable, it isn't restored, and focus doesn't move to another
  // view either.
  GetFocusManager()->SetKeyboardAccessible(false);
  EXPECT_FALSE(GetFocusManager()->RestoreFocusedView());
  EXPECT_EQ(nullptr, GetFocusManager()->GetFocusedView());

  view3->RequestFocus();
  EXPECT_EQ(view3, GetFocusManager()->GetFocusedView());
  GetFocusManager()->StoreFocusedView(false);
  EXPECT_EQ(nullptr, GetFocusManager()->GetFocusedView());

  // Turn on full keyboard access mode and restore focused view. Since view3 is
  // still focusable, view3 should have focus.
  GetFocusManager()->SetKeyboardAccessible(true);
  EXPECT_TRUE(GetFocusManager()->RestoreFocusedView());
  EXPECT_EQ(view3, GetFocusManager()->GetFocusedView());
}

// Test that View::RequestFocus() respects full keyboard access mode.
TEST_F(FocusManagerTest, RequestFocus) {
  View* view1 = new View();
  View* view2 = new View();

  // Make view1 always focusable, view2 only focusable in accessibility mode.
  view1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  view2->SetFocusBehavior(View::FocusBehavior::ACCESSIBLE_ONLY);

  // Adds views to the view hierarchy.
  GetWidget()->GetRootView()->AddChildViewRaw(view1);
  GetWidget()->GetRootView()->AddChildViewRaw(view2);

  // Verify view1 can always get focus via View::RequestFocus, while view2 can
  // only get focus in full keyboard accessibility mode.
  EXPECT_TRUE(GetFocusManager()->keyboard_accessible());
  view1->RequestFocus();
  EXPECT_EQ(view1, GetFocusManager()->GetFocusedView());
  view2->RequestFocus();
  EXPECT_EQ(view2, GetFocusManager()->GetFocusedView());

  // Toggle full keyboard accessibility.
  GetFocusManager()->SetKeyboardAccessible(false);

  GetFocusManager()->ClearFocus();
  EXPECT_NE(view1, GetFocusManager()->GetFocusedView());
  view1->RequestFocus();
  EXPECT_EQ(view1, GetFocusManager()->GetFocusedView());
  view2->RequestFocus();
  EXPECT_EQ(view1, GetFocusManager()->GetFocusedView());
}

#endif

TEST_F(FocusManagerTest, SetKeyboardAccessibleObservation) {
  auto* focus_manager = GetFocusManager();
  focus_manager->SetKeyboardAccessible(false);

  DidChangeFocusListener listener;
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      focus_manager_observation{&listener};
  focus_manager_observation.Observe(GetFocusManager());
  EXPECT_THAT(listener.keyboard_accessible_changes(), testing::ElementsAre());

  focus_manager->SetKeyboardAccessible(true);
  EXPECT_THAT(listener.keyboard_accessible_changes(),
              testing::ElementsAre(true));

  focus_manager->SetKeyboardAccessible(true);
  EXPECT_THAT(listener.keyboard_accessible_changes(),
              testing::ElementsAre(true));

  focus_manager->SetKeyboardAccessible(false);
  EXPECT_THAT(listener.keyboard_accessible_changes(),
              testing::ElementsAre(true, false));
}

namespace {

// Trivial WidgetDelegate implementation that allows setting return value of
// ShouldAdvanceFocusToTopLevelWidget().
class AdvanceFocusWidgetDelegate : public WidgetDelegate {
 public:
  explicit AdvanceFocusWidgetDelegate(Widget* widget) : widget_(widget) {}
  AdvanceFocusWidgetDelegate(const AdvanceFocusWidgetDelegate&) = delete;
  AdvanceFocusWidgetDelegate& operator=(const AdvanceFocusWidgetDelegate&) =
      delete;
  ~AdvanceFocusWidgetDelegate() override = default;

  // WidgetDelegate:
  Widget* GetWidget() override { return widget_; }
  const Widget* GetWidget() const override { return widget_; }

 private:
  raw_ptr<Widget> widget_;
};

}  // namespace

class FocusManagerTestBubbleDialogDelegateView
    : public BubbleDialogDelegateView {
 public:
  explicit FocusManagerTestBubbleDialogDelegateView(View* anchor)
      : BubbleDialogDelegateView(anchor, BubbleBorder::NONE) {
    DialogDelegate::SetButtons(
        static_cast<int>(ui::mojom::DialogButton::kNone));
  }
  FocusManagerTestBubbleDialogDelegateView(
      const FocusManagerTestBubbleDialogDelegateView&) = delete;
  FocusManagerTestBubbleDialogDelegateView& operator=(
      const FocusManagerTestBubbleDialogDelegateView&) = delete;
  ~FocusManagerTestBubbleDialogDelegateView() override = default;

  static FocusManagerTestBubbleDialogDelegateView* CreateAndShowBubble(
      View* anchor) {
    auto* bubble = new FocusManagerTestBubbleDialogDelegateView(anchor);
    Widget* bubble_widget = BubbleDialogDelegateView::CreateBubble(bubble);
    bubble_widget->SetFocusTraversableParent(
        bubble->anchor_widget()->GetFocusTraversable());
    bubble_widget->SetFocusTraversableParentView(anchor);
    bubble->set_close_on_deactivate(false);
    bubble_widget->Show();
    return bubble;
  }

  // If this is called, the bubble will be forced to use a NativeWidgetAura.
  // If not set, it might get a DesktopNativeWidgetAura depending on the
  // platform and other factors.
  void UseNativeWidgetAura() { use_native_widget_aura_ = true; }

  void OnBeforeBubbleWidgetInit(Widget::InitParams* params,
                                Widget* widget) const override {
#if defined(USE_AURA)
    if (use_native_widget_aura_) {
      params->native_widget =
          new test::TestPlatformNativeWidget<NativeWidgetAura>(widget, false,
                                                               nullptr);
    }
#endif  // USE_AURA
  }

 private:
  bool use_native_widget_aura_ = false;
};

// Verifies focus wrapping happens in the same widget.
TEST_F(FocusManagerTest, AdvanceFocusStaysInWidget) {
  // Add |widget_view| as a child of the Widget.
  View* widget_view = new View;
  widget_view->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  widget_view->SetBounds(20, 0, 20, 20);
  GetContentsView()->AddChildViewRaw(widget_view);

  // Create a widget with two views, focus the second.
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.child = true;
  params.bounds = gfx::Rect(10, 10, 100, 100);
  params.parent = GetWidget()->GetNativeView();
  auto child_widget = std::make_unique<Widget>();
  std::unique_ptr<AdvanceFocusWidgetDelegate> delegate_owned =
      std::make_unique<AdvanceFocusWidgetDelegate>(child_widget.get());
  params.delegate = delegate_owned.get();
  params.delegate->RegisterDeleteDelegateCallback(
      WidgetDelegate::RegisterDeleteCallbackPassKey(),
      base::DoNothingWithBoundArgs(std::move(delegate_owned)));
  child_widget->Init(std::move(params));

  View* view1 = new View;
  view1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  view1->SetBounds(0, 0, 20, 20);
  View* view2 = new View;
  view2->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  view2->SetBounds(20, 0, 20, 20);
  child_widget->client_view()->AddChildViewRaw(view1);
  child_widget->client_view()->AddChildViewRaw(view2);
  child_widget->Show();
  view2->RequestFocus();
  EXPECT_EQ(view2, GetFocusManager()->GetFocusedView());

  // Advance focus backwards, which should focus the first.
  GetFocusManager()->AdvanceFocus(false);
  EXPECT_EQ(view1, GetFocusManager()->GetFocusedView());

  // Focus forward to |view2|.
  GetFocusManager()->AdvanceFocus(true);
  EXPECT_EQ(view2, GetFocusManager()->GetFocusedView());

  // And forward again, wrapping back to |view1|.
  GetFocusManager()->AdvanceFocus(true);
  EXPECT_EQ(view1, GetFocusManager()->GetFocusedView());
}

TEST_F(FocusManagerTest, NavigateIntoAnchoredDialog) {
  // The parent Widget has four focusable views. A child widget dialog has
  // two focusable views, and it's anchored to the 3rd parent view. Ensure
  // that focus traverses into the anchored dialog after the 3rd parent
  // view, and then back to the 4th parent view.

  View* parent1 = new View();
  View* parent2 = new View();
  View* parent3 = new View();
  View* parent4 = new View();

  parent1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  parent2->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  parent3->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  parent4->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  GetWidget()->GetRootView()->AddChildViewRaw(parent1);
  GetWidget()->GetRootView()->AddChildViewRaw(parent2);
  GetWidget()->GetRootView()->AddChildViewRaw(parent3);
  GetWidget()->GetRootView()->AddChildViewRaw(parent4);

  // Add an unfocusable child view to the dialog anchor view. This is a
  // regression test that makes sure focus is able to navigate past unfocusable
  // children and try to go into the anchored dialog. |kAnchoredDialogKey| was
  // previously not checked if a recursive search to find a focusable child view
  // was attempted (and failed), so the dialog would previously be skipped.
  parent3->AddChildViewRaw(new View());

  BubbleDialogDelegateView* bubble_delegate =
      FocusManagerTestBubbleDialogDelegateView::CreateAndShowBubble(parent3);
  Widget* bubble_widget = bubble_delegate->GetWidget();

  View* child1 = new View();
  View* child2 = new View();
  child1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  child2->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  bubble_widget->GetRootView()->AddChildViewRaw(child1);
  bubble_widget->GetRootView()->AddChildViewRaw(child2);

  parent1->RequestFocus();

  // Navigate forwards
  GetWidget()->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(parent2->HasFocus());
  GetWidget()->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(parent3->HasFocus());
  GetWidget()->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(child1->HasFocus());
  bubble_widget->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(child2->HasFocus());
  bubble_widget->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(parent4->HasFocus());

  // Navigate backwards
  GetWidget()->GetFocusManager()->AdvanceFocus(true);
  EXPECT_TRUE(child2->HasFocus());
  bubble_widget->GetFocusManager()->AdvanceFocus(true);
  EXPECT_TRUE(child1->HasFocus());
  bubble_widget->GetFocusManager()->AdvanceFocus(true);
  EXPECT_TRUE(parent3->HasFocus());
}

#if BUILDFLAG(IS_MAC)
// Tests that activating a widget whose stored focus view isn't focusable in the
// current mode (an ACCESSIBLE_ONLY view with Full Keyboard Access off) doesn't
// move focus out of the widget into its focus traversable parent.
// Regression test for crbug.com/576344604.
TEST_F(FocusManagerTest,
       ActivationDoesNotTraverseOutFromUnfocusableStoredView) {
  ui::test::ScopedFakeFullKeyboardAccess::GetInstance()
      ->set_full_keyboard_access_state(false);

  View* anchor = GetContentsView()->AddChildView(std::make_unique<View>());
  anchor->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  View* parent_view = GetContentsView()->AddChildView(std::make_unique<View>());
  parent_view->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  auto* bubble = new FocusManagerTestBubbleDialogDelegateView(anchor);
  View* bubble_view = bubble->AddChildView(std::make_unique<View>());
  bubble_view->SetFocusBehavior(View::FocusBehavior::ACCESSIBLE_ONLY);
  Widget* bubble_widget = BubbleDialogDelegateView::CreateBubble(bubble);
  bubble_widget->SetFocusTraversableParent(GetWidget()->GetFocusTraversable());
  bubble_widget->SetFocusTraversableParentView(anchor);
  bubble->set_close_on_deactivate(false);
  bubble_widget->ShowInactive();
  ASSERT_TRUE(GetWidget()->IsActive());
  ASSERT_FALSE(bubble_widget->IsActive());

  // Like Widget::SetInitialFocus() does for a widget shown inactive.
  FocusManager* bubble_focus_manager = bubble_widget->GetFocusManager();
  bubble_focus_manager->SetStoredFocusView(bubble_view);
  ASSERT_FALSE(bubble_focus_manager->keyboard_accessible());

  bubble_widget->Activate();
  EXPECT_TRUE(bubble_widget->IsActive());
  EXPECT_EQ(nullptr, bubble_focus_manager->GetFocusedView());
  EXPECT_FALSE(anchor->HasFocus());
  EXPECT_FALSE(parent_view->HasFocus());
}
#endif  // BUILDFLAG(IS_MAC)

TEST_F(FocusManagerTest, AnchoredDialogOnContainerView) {
  // The parent Widget has four focusable views, with the middle two views
  // inside of a non-focusable grouping View. A child widget dialog has
  // two focusable views, and it's anchored to the group View. Ensure
  // that focus traverses into the anchored dialog after the 3rd parent
  // view, and then back to the 4th parent view.

  View* parent1 = new View();
  View* parent2 = new View();
  View* parent3 = new View();
  View* parent4 = new View();
  View* parent_group = new View();

  parent1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  parent2->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  parent3->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  parent4->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  GetWidget()->GetRootView()->AddChildViewRaw(parent1);
  GetWidget()->GetRootView()->AddChildViewRaw(parent_group);
  parent_group->AddChildViewRaw(parent2);
  parent_group->AddChildViewRaw(parent3);
  GetWidget()->GetRootView()->AddChildViewRaw(parent4);

  BubbleDialogDelegateView* bubble_delegate =
      FocusManagerTestBubbleDialogDelegateView::CreateAndShowBubble(parent3);
  Widget* bubble_widget = bubble_delegate->GetWidget();

  View* child1 = new View();
  View* child2 = new View();
  child1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  child2->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  bubble_widget->GetRootView()->AddChildViewRaw(child1);
  bubble_widget->GetRootView()->AddChildViewRaw(child2);

  parent1->RequestFocus();

  // Navigate forwards
  GetWidget()->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(parent2->HasFocus());
  GetWidget()->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(parent3->HasFocus());
  GetWidget()->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(child1->HasFocus());
  bubble_widget->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(child2->HasFocus());
  bubble_widget->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(parent4->HasFocus());

  // Navigate backwards
  GetWidget()->GetFocusManager()->AdvanceFocus(true);
  EXPECT_TRUE(child2->HasFocus());
  bubble_widget->GetFocusManager()->AdvanceFocus(true);
  EXPECT_TRUE(child1->HasFocus());
  bubble_widget->GetFocusManager()->AdvanceFocus(true);
  EXPECT_TRUE(parent3->HasFocus());
}

// Checks that focus traverses from a View to a bubble anchored at that View
// when in a pane.
TEST_F(FocusManagerTest, AnchoredDialogInPane) {
  // Set up a focusable view (to which we will anchor our bubble) inside an
  // AccessiblePaneView.
  View* root_view = GetWidget()->GetRootView();
  AccessiblePaneView* pane =
      root_view->AddChildView(std::make_unique<AccessiblePaneView>());
  View* anchor = pane->AddChildView(std::make_unique<View>());
  anchor->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  BubbleDialogDelegateView* bubble =
      FocusManagerTestBubbleDialogDelegateView::CreateAndShowBubble(anchor);

  // We need a focusable view inside our bubble to check that focus traverses
  // in.
  View* bubble_child = bubble->AddChildView(std::make_unique<View>());
  bubble_child->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  // Verify that, when in pane focus mode, focus advances from the anchor view
  // to inside the bubble.
  pane->SetPaneFocus(anchor);
  EXPECT_TRUE(anchor->HasFocus());
  GetWidget()->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(bubble_child->HasFocus());
}

// Test that a focused view has a visible focus ring.
// This test uses FlexLayout intentionally because it had issues showing focus
// rings.
TEST_F(FocusManagerTest, FocusRing) {
  GetContentsView()->SetLayoutManager(std::make_unique<FlexLayout>());
  View* view = GetContentsView()->AddChildView(
      std::make_unique<StaticSizedView>(gfx::Size(10, 10)));
  GetContentsView()->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  view->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  FocusRing::Install(GetContentsView());
  FocusRing::Install(view);

  GetContentsView()->RequestFocus();
  test::RunScheduledLayout(GetWidget());
  EXPECT_TRUE(GetContentsView()->HasFocus());
  EXPECT_TRUE(FocusRing::Get(GetContentsView())->GetVisible());
  EXPECT_FALSE(view->HasFocus());
  EXPECT_FALSE(FocusRing::Get(view)->GetVisible());

  view->RequestFocus();
  test::RunScheduledLayout(GetWidget());
  EXPECT_FALSE(GetContentsView()->HasFocus());
  EXPECT_FALSE(FocusRing::Get(GetContentsView())->GetVisible());
  EXPECT_TRUE(view->HasFocus());
  EXPECT_TRUE(FocusRing::Get(view)->GetVisible());
}

#if BUILDFLAG(ENABLE_DESKTOP_AURA)
// This test is specifically for the permutation where the main widget is a
// DesktopNativeWidgetAura and the bubble is a NativeWidgetAura. When focus
// moves back from the bubble to the parent widget, ensure that the DNWA's aura
// window is focused.
class DesktopNativeViewFocusManagerTest : public FocusManagerTest {
 public:
  DesktopNativeViewFocusManagerTest() = default;
  DesktopNativeViewFocusManagerTest(const DesktopNativeViewFocusManagerTest&) = delete;
  DesktopNativeViewFocusManagerTest& operator=(
      const DesktopNativeViewFocusManagerTest&) = delete;
  ~DesktopNativeViewFocusManagerTest() override = default;

  // FocusManagerTest:
  void SetUp() override {
    set_native_widget_type(NativeWidgetType::kDesktop);
    FocusManagerTest::SetUp();
  }
};

TEST_F(DesktopNativeViewFocusManagerTest, AnchoredDialogInDesktopNativeWidgetAura) {
  auto widget = std::make_unique<Widget>();
  Widget::InitParams params = CreateParams(
      Widget::InitParams::CLIENT_OWNS_WIDGET, Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(0, 0, 1024, 768);
  widget->Init(std::move(params));
  widget->Show();
  widget->Activate();

  View* parent1 = new View();
  View* parent2 = new View();

  parent1->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  parent2->SetFocusBehavior(View::FocusBehavior::ALWAYS);

  widget->GetRootView()->AddChildViewRaw(parent1);
  widget->GetRootView()->AddChildViewRaw(parent2);

  FocusManagerTestBubbleDialogDelegateView* bubble_delegate =
      FocusManagerTestBubbleDialogDelegateView::CreateAndShowBubble(parent2);
  Widget* bubble_widget = bubble_delegate->GetWidget();
  bubble_delegate->UseNativeWidgetAura();

  View* child = new View();
  child->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  bubble_widget->GetRootView()->AddChildViewRaw(child);

  // In order to pass the accessibility paint checks, focusable views must have
  // a valid role.
  parent1->GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
  parent2->GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
  child->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);

  // In order to pass the accessibility paint checks, focusable views must have
  // a non-empty accessible name, or have their name set to explicitly empty.
  parent1->GetViewAccessibility().SetName(u"Parent 1",
                                          ax::mojom::NameFrom::kAttribute);
  parent2->GetViewAccessibility().SetName(
      u"", ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
  child->GetViewAccessibility().SetName("uChild",
                                        ax::mojom::NameFrom::kAttribute);

  widget->Activate();
  parent1->RequestFocus();

  // Initially the outer widget's window is focused.
  aura::client::FocusClient* focus_client =
      aura::client::GetFocusClient(widget->GetNativeView());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return widget->GetNativeView() == focus_client->GetFocusedWindow();
  }));

  // Navigate forwards
  widget->GetFocusManager()->AdvanceFocus(false);
  ASSERT_TRUE(base::test::RunUntil([&]() { return parent2->HasFocus(); }));
  widget->GetFocusManager()->AdvanceFocus(false);
  EXPECT_TRUE(child->HasFocus());

  // Now the bubble widget's window is focused.
  ASSERT_NE(widget->GetNativeView(), focus_client->GetFocusedWindow());
  ASSERT_EQ(bubble_widget->GetNativeView(), focus_client->GetFocusedWindow());

  // Navigate backwards
  bubble_widget->GetFocusManager()->AdvanceFocus(true);
  EXPECT_TRUE(parent2->HasFocus());

  // Finally, the outer widget's window should be focused again.
  ASSERT_EQ(widget->GetNativeView(), focus_client->GetFocusedWindow());
}
#endif

#if defined(USE_AURA)
class RedirectToParentFocusManagerTest : public FocusManagerTest {
 public:
  RedirectToParentFocusManagerTest() = default;
  RedirectToParentFocusManagerTest(const RedirectToParentFocusManagerTest&) =
      delete;
  RedirectToParentFocusManagerTest& operator=(
      const RedirectToParentFocusManagerTest&) = delete;
  ~RedirectToParentFocusManagerTest() override = default;

  // FocusManagerTest:
  void SetUp() override {
    FocusManagerTest::SetUp();

    View* anchor =
        GetWidget()->GetRootView()->AddChildView(std::make_unique<View>());
    anchor->SetFocusBehavior(View::FocusBehavior::ALWAYS);

    bubble_ =
        FocusManagerTestBubbleDialogDelegateView::CreateAndShowBubble(anchor);
    Widget* bubble_widget = bubble_->GetWidget();

    parent_focus_manager_ = anchor->GetFocusManager();
    bubble_focus_manager_ = bubble_widget->GetFocusManager();
  }

  void TearDown() override {
    parent_focus_manager_ = nullptr;
    bubble_focus_manager_ = nullptr;
    bubble_ = nullptr;
    FocusManagerFactory::Install(nullptr);
    FocusManagerTest::TearDown();
  }

 protected:
  raw_ptr<FocusManager> parent_focus_manager_ = nullptr;
  raw_ptr<FocusManager> bubble_focus_manager_ = nullptr;
  raw_ptr<BubbleDialogDelegateView> bubble_ = nullptr;
};

// Test that when an accelerator is sent to a bubble that isn't registered,
// the bubble's parent handles it instead.
TEST_F(RedirectToParentFocusManagerTest, ParentHandlesAcceleratorFromBubble) {
  ui::Accelerator return_accelerator(ui::VKEY_RETURN, ui::EF_NONE);
  ui::TestAcceleratorTarget parent_return_target(true);
  Widget* bubble_widget = bubble_->GetWidget();

  EXPECT_EQ(0, parent_return_target.accelerator_count());
  parent_focus_manager_->RegisterAccelerator(
      return_accelerator, ui::AcceleratorManager::kNormalPriority,
      &parent_return_target);

  EXPECT_TRUE(
      !bubble_focus_manager_->IsAcceleratorRegistered(return_accelerator));

  // The bubble should be closed after parent processed accelerator only if
  // close_on_deactivate is true.
  bubble_->set_close_on_deactivate(false);
  // Accelerator was processed by the parent.
  EXPECT_TRUE(bubble_focus_manager_->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(parent_return_target.accelerator_count(), 1);
  EXPECT_FALSE(bubble_widget->IsClosed());

  // Reset focus to the bubble widget. Focus was set to the the main widget
  // to process accelerator.
  bubble_focus_manager_->SetFocusedView(bubble_widget->GetRootView());

  bubble_->set_close_on_deactivate(true);
  EXPECT_TRUE(bubble_focus_manager_->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(parent_return_target.accelerator_count(), 2);
  EXPECT_TRUE(bubble_widget->IsClosed());
}

// Test that when an accelerator is sent to a bubble that is registered on both
// it and its parent, the bubble handles it.
TEST_F(RedirectToParentFocusManagerTest, BubbleHandlesRegisteredAccelerators) {
  ui::Accelerator return_accelerator(ui::VKEY_RETURN, ui::EF_NONE);
  ui::TestAcceleratorTarget parent_return_target(true);
  ui::TestAcceleratorTarget bubble_return_target(true);
  Widget* bubble_widget = bubble_->GetWidget();

  EXPECT_EQ(0, bubble_return_target.accelerator_count());
  EXPECT_EQ(0, parent_return_target.accelerator_count());

  bubble_focus_manager_->RegisterAccelerator(
      return_accelerator, ui::AcceleratorManager::kNormalPriority,
      &bubble_return_target);
  parent_focus_manager_->RegisterAccelerator(
      return_accelerator, ui::AcceleratorManager::kNormalPriority,
      &parent_return_target);

  // The bubble shouldn't be closed after it processed accelerator without
  // passing it to the parent.
  bubble_->set_close_on_deactivate(true);
  // Accelerator was processed by the bubble and not by the parent.
  EXPECT_TRUE(bubble_focus_manager_->ProcessAccelerator(return_accelerator));
  EXPECT_EQ(1, bubble_return_target.accelerator_count());
  EXPECT_EQ(0, parent_return_target.accelerator_count());
  EXPECT_FALSE(bubble_widget->IsClosed());
}

// Test that when an accelerator is sent to a bubble that isn't registered
// for either the bubble or the bubble's parent, the bubble isn't closed.
TEST_F(RedirectToParentFocusManagerTest, NotProcessedAccelerator) {
  ui::Accelerator return_accelerator(ui::VKEY_RETURN, ui::EF_NONE);
  Widget* bubble_widget = bubble_->GetWidget();

  EXPECT_TRUE(
      !bubble_focus_manager_->IsAcceleratorRegistered(return_accelerator));
  EXPECT_TRUE(
      !parent_focus_manager_->IsAcceleratorRegistered(return_accelerator));

  // The bubble shouldn't be closed if the accelerator was passed to the parent
  // but the parent didn't process it.
  bubble_->set_close_on_deactivate(true);
  EXPECT_FALSE(bubble_focus_manager_->ProcessAccelerator(return_accelerator));
  EXPECT_FALSE(bubble_widget->IsClosed());
}

// View that requests raw key events and marks received key events as handled,
// modeling a focused WebView/RenderWidgetHostView.
class KeyEventConsumingView : public View {
  METADATA_HEADER(KeyEventConsumingView, View)

 public:
  KeyEventConsumingView() { SetFocusBehavior(FocusBehavior::ALWAYS); }
  KeyEventConsumingView(const KeyEventConsumingView&) = delete;
  KeyEventConsumingView& operator=(const KeyEventConsumingView&) = delete;
  ~KeyEventConsumingView() override = default;

  int key_events_received() const { return key_events_received_; }

  // View:
  bool SkipDefaultKeyEventProcessing(const ui::KeyEvent& event) override {
    return true;
  }
  bool OnKeyPressed(const ui::KeyEvent& event) override {
    ++key_events_received_;
    return true;
  }

 private:
  int key_events_received_ = 0;
};

BEGIN_METADATA(KeyEventConsumingView)
END_METADATA

// Verifies that FocusManagerEventHandler skips high-priority accelerators when
// the key is locked via KeyboardLock, except for ESCAPE.
TEST_F(FocusManagerTest, FocusManagerEventHandlerSkipsLockedKeys) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(features::kSystemKeyboardLock);

  KeyEventConsumingView* view = GetContentsView()->AddChildView(
      std::make_unique<KeyEventConsumingView>());
  view->RequestFocus();
  ASSERT_EQ(view, GetFocusManager()->GetFocusedView());

  ui::Accelerator alt_d_accelerator(ui::VKEY_D, ui::EF_ALT_DOWN);
  ui::Accelerator escape_accelerator(ui::VKEY_ESCAPE, ui::EF_NONE);
  ui::TestAcceleratorTarget high_priority_target(true);
  GetFocusManager()->RegisterAccelerator(alt_d_accelerator,
                                         ui::AcceleratorManager::kHighPriority,
                                         &high_priority_target);
  GetFocusManager()->RegisterAccelerator(escape_accelerator,
                                         ui::AcceleratorManager::kHighPriority,
                                         &high_priority_target);

  std::unique_ptr<aura::ScopedKeyboardHook> keyboard_hook =
      GetWidget()->GetNativeWindow()->CaptureSystemKeyEvents(std::nullopt);
  ASSERT_TRUE(keyboard_hook);

  // Locked non-Escape key should not be consumed by FocusManagerEventHandler
  // in EP_PRETARGET and should be delivered to the focused view.
  ui::KeyEvent alt_d_event(ui::EventType::kKeyPressed, ui::VKEY_D,
                           ui::DomCode::US_D, ui::EF_ALT_DOWN);
  ui::EventDispatchDetails details =
      GetEventSink()->OnEventFromSource(&alt_d_event);
  ASSERT_FALSE(details.dispatcher_destroyed);
  EXPECT_EQ(0, high_priority_target.accelerator_count());
  EXPECT_EQ(1, view->key_events_received());

  // Escape is never considered locked and should still be processed by
  // FocusManagerEventHandler in EP_PRETARGET.
  ui::KeyEvent escape_event(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                            ui::DomCode::ESCAPE, ui::EF_NONE);
  details = GetEventSink()->OnEventFromSource(&escape_event);
  ASSERT_FALSE(details.dispatcher_destroyed);
  EXPECT_EQ(1, high_priority_target.accelerator_count());
  EXPECT_EQ(1, view->key_events_received());

  // After releasing KeyboardLock, the high-priority accelerator is processed in
  // EP_PRETARGET before reaching the focused view.
  keyboard_hook.reset();
  ui::KeyEvent alt_d_event2(ui::EventType::kKeyPressed, ui::VKEY_D,
                            ui::DomCode::US_D, ui::EF_ALT_DOWN);
  details = GetEventSink()->OnEventFromSource(&alt_d_event2);
  ASSERT_FALSE(details.dispatcher_destroyed);
  EXPECT_EQ(2, high_priority_target.accelerator_count());
  EXPECT_EQ(1, view->key_events_received());
}

#endif

// Regression tests for crashes during callbacks.

namespace {

class MockFocusChangeListener : public FocusChangeListener {
 public:
  MockFocusChangeListener() = default;
  ~MockFocusChangeListener() override = default;

  MOCK_METHOD(void, OnWillChangeFocus, (View*, View*), (override));
  MOCK_METHOD(void, OnDidChangeFocus, (View*, View*), (override));
};

}  // namespace

TEST_F(FocusManagerTest,
       ShouldNotCrashIfViewDestroyedDuringAdvance_WillChangeFocus) {
  MockFocusChangeListener listener;

  auto event_list = base::MakeRefCounted<FocusTestEventList>();
  const int kView1ID = 1;
  const int kView2ID = 2;
  ViewTracker view1(GetContentsView()->AddChildView(
      std::make_unique<SimpleTestView>(event_list, kView1ID)));
  ViewTracker view2(GetContentsView()->AddChildView(
      std::make_unique<SimpleTestView>(event_list, kView2ID)));
  view1.view()->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  view2.view()->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  view1.view()->RequestFocus();
  GetFocusManager()->AddFocusChangeListener(&listener);
  EXPECT_CALL(listener, OnWillChangeFocus)
      .WillOnce([this](View* prev, View* next) {
        GetContentsView()->RemoveChildViewT(next);
      });
  GetFocusManager()->AdvanceFocus(false);
  EXPECT_FALSE(view2);

  GetFocusManager()->ClearFocus();
  GetFocusManager()->RemoveFocusChangeListener(&listener);
}

namespace {

// Removes itself from its parent during the specified focus event.
//
// Destroying a View from inside its own focus callbacks is unsupported, and
// code must not follow this pattern: it should defer the destruction until the
// entire callback sequence has completed. The tests below only check that
// View::Focus() and View::Blur() stop touching a View once it is destroyed, so
// that code which does this anyway does not cause a use-after-free.
class SelfDestructingView : public View {
  METADATA_HEADER(SelfDestructingView, View)
 public:
  explicit SelfDestructingView(FocusTestEventType event) : event_(event) {
    SetFocusBehavior(FocusBehavior::ALWAYS);
  }
  void OnFocus() override {
    if (event_ == ON_FOCUS) {
      // Unsupported pattern, see the class comment.
      parent()->RemoveChildViewT(this);
    }
  }
  void OnBlur() override {
    if (event_ == ON_BLUR) {
      parent()->RemoveChildViewT(this);
    }
  }

 private:
  const FocusTestEventType event_;
};

BEGIN_METADATA(SelfDestructingView)
END_METADATA

}  // namespace

// Ensure graceful handling of View destruction during OnFocus(). This is
// unsupported behavior that code should not rely on; see SelfDestructingView.
TEST_F(FocusManagerTest, ViewDestroyedInOnFocus) {
  ViewTracker view(GetContentsView()->AddChildView(
      std::make_unique<SelfDestructingView>(ON_FOCUS)));
  view.view()->RequestFocus();
  EXPECT_FALSE(view);
  EXPECT_EQ(nullptr, GetFocusManager()->GetFocusedView());
}

// Ensure graceful handling of View destruction during OnBlur().
TEST_F(FocusManagerTest, ViewDestroyedInOnBlur) {
  ViewTracker view(GetContentsView()->AddChildView(
      std::make_unique<SelfDestructingView>(ON_BLUR)));
  View* next = GetContentsView()->AddChildView(std::make_unique<View>());
  next->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  view.view()->RequestFocus();
  ASSERT_EQ(view.view(), GetFocusManager()->GetFocusedView());
  next->RequestFocus();
  EXPECT_FALSE(view);
  EXPECT_EQ(next, GetFocusManager()->GetFocusedView());
}

TEST_F(FocusManagerTest,
       ShouldNotCrashIfViewDestroyedDuringAdvance_DidChangeFocus) {
  MockFocusChangeListener listener;

  auto event_list = base::MakeRefCounted<FocusTestEventList>();
  const int kView1ID = 1;
  const int kView2ID = 2;
  ViewTracker view1(GetContentsView()->AddChildView(
      std::make_unique<SimpleTestView>(event_list, kView1ID)));
  ViewTracker view2(GetContentsView()->AddChildView(
      std::make_unique<SimpleTestView>(event_list, kView2ID)));
  view1.view()->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  view2.view()->SetFocusBehavior(View::FocusBehavior::ALWAYS);
  view1.view()->RequestFocus();
  GetFocusManager()->AddFocusChangeListener(&listener);
  EXPECT_CALL(listener, OnDidChangeFocus)
      .WillOnce([this](View* prev, View* next) {
        GetContentsView()->RemoveChildViewT(next);
      });
  EXPECT_CALL(listener, OnDidChangeFocus(testing::_, nullptr));
  GetFocusManager()->AdvanceFocus(false);
  EXPECT_FALSE(view2);

  GetFocusManager()->ClearFocus();
  GetFocusManager()->RemoveFocusChangeListener(&listener);
}

// Fixture providing shared setup and focus/blur verification helpers for frame
// replacement and `kRetainsFocusWhenReparented` tests.
class FocusManagerReparentingTest : public FocusManagerTest {
 public:
  FocusManagerReparentingTest() = default;
  FocusManagerReparentingTest(const FocusManagerReparentingTest&) = delete;
  FocusManagerReparentingTest& operator=(const FocusManagerReparentingTest&) =
      delete;
  ~FocusManagerReparentingTest() override = default;

 protected:
  // Adds a focusable `SimpleTestView` to `parent`, focuses it, and clears the
  // initial focus event so later assertions observe only post-setup events.
  SimpleTestView* AddFocusedTestView(View* parent) {
    SimpleTestView* view = parent->AddChildView(
        std::make_unique<SimpleTestView>(event_list_, /*view_id=*/1));
    view->RequestFocus();
    EXPECT_EQ(1u, event_list_->vec.size());
    if (!event_list_->vec.empty()) {
      EXPECT_EQ(ON_FOCUS, event_list_->vec[0].type);
    }
    EXPECT_EQ(view, GetFocusManager()->GetFocusedView());
    event_list_->vec.clear();
    return view;
  }

  // Adds a container with `kRetainsFocusWhenReparented` set to `parent`, along
  // with a focused `SimpleTestView` child inside it.
  std::pair<View*, SimpleTestView*> AddFocusedReparentableContainer(
      View* parent) {
    View* container = parent->AddChildView(std::make_unique<View>());
    container->SetProperty(kRetainsFocusWhenReparented, /*value=*/true);
    return {container, AddFocusedTestView(container)};
  }

  // Moves an already-parented `view` into `new_parent`. `AddChildViewRaw()` is
  // required to exercise atomic reparenting (`new_parent` non-null), because
  // `RemoveChildViewT()` detaches `view` with a null `new_parent` first.
  void ReparentView(View* view, View* new_parent) {
    new_parent->AddChildViewRaw(view);
  }

  // Replaces the widget's `FrameView` via `NonClientView::SetFrameView()`.
  void ReplaceFrameView() {
    GetWidget()->non_client_view()->SetFrameView(
        GetWidget()->CreateFrameView());
  }

  // Creates and initializes a child `Widget` parented to `GetWidget()`.
  std::unique_ptr<Widget> CreateChildWidget() {
    Widget::InitParams params =
        CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                     Widget::InitParams::TYPE_WINDOW);
    params.child = true;
    params.bounds =
        gfx::Rect(/*x=*/10, /*y=*/10, /*width=*/100, /*height=*/100);
    params.parent = GetWidget()->GetNativeView();
    auto child_widget = std::make_unique<Widget>();
    child_widget->Init(std::move(params));
    return child_widget;
  }

  // Verifies that `expected_view` remains both the focused and stored focus
  // view without any focus or blur events firing.
  void ExpectFocusRetained(const View* expected_view) {
    EXPECT_TRUE(event_list_->vec.empty());
    EXPECT_EQ(expected_view, GetFocusManager()->GetFocusedView());
    EXPECT_EQ(expected_view, GetFocusManager()->GetStoredFocusView());
  }

  // Verifies that focus and stored focus were cleared with a single `ON_BLUR`.
  void ExpectFocusClearedWithSingleBlur() {
    ASSERT_EQ(1u, event_list_->vec.size());
    EXPECT_EQ(ON_BLUR, event_list_->vec[0].type);
    EXPECT_EQ(nullptr, GetFocusManager()->GetFocusedView());
    EXPECT_EQ(nullptr, GetFocusManager()->GetStoredFocusView());
  }

  // Verifies that `child` was blurred before `RemovedFromWidget()` ran and that
  // focus was cleared.
  void ExpectDetachedFromWidgetWithBlur(const SimpleTestView* child) {
    ExpectFocusClearedWithSingleBlur();
    EXPECT_FALSE(child->had_focus_in_removed_from_widget());
    EXPECT_TRUE(child->blurred_before_removed_from_widget());
  }

  // Records `OnFocus()` and `OnBlur()` events for `SimpleTestView` instances.
  scoped_refptr<FocusTestEventList> event_list_ =
      base::MakeRefCounted<FocusTestEventList>();
};

TEST_F(FocusManagerReparentingTest,
       SetFrameViewPreservesClientViewFocusWithoutBlur) {
  SimpleTestView* view = AddFocusedTestView(GetContentsView());
  MockFocusChangeListener listener;
  EXPECT_CALL(listener, OnWillChangeFocus).Times(0);
  EXPECT_CALL(listener, OnDidChangeFocus).Times(0);
  base::ScopedObservation<FocusManager, FocusChangeListener> observation(
      &listener);
  observation.Observe(GetFocusManager());

  ReplaceFrameView();

  ExpectFocusRetained(view);
}

TEST_F(FocusManagerReparentingTest, SetFrameViewClearsOldFrameViewFocus) {
  AddFocusedTestView(GetWidget()->non_client_view()->frame_view());

  ReplaceFrameView();

  ExpectFocusClearedWithSingleBlur();
}

TEST_F(FocusManagerReparentingTest,
       RetainsFocusWhenFlaggedViewReparentedWithinSameWidget) {
  View* old_parent = GetContentsView()->AddChildView(std::make_unique<View>());
  View* new_parent = GetContentsView()->AddChildView(std::make_unique<View>());
  auto [container, child] = AddFocusedReparentableContainer(old_parent);

  ReparentView(container, new_parent);

  ExpectFocusRetained(child);
}

TEST_F(FocusManagerReparentingTest, ClearsFocusWhenFlaggedViewDetached) {
  auto [container, child] = AddFocusedReparentableContainer(GetContentsView());

  std::unique_ptr<View> detached =
      GetContentsView()->RemoveChildViewT(container);

  ExpectDetachedFromWidgetWithBlur(child);
}

TEST_F(FocusManagerReparentingTest,
       ClearsFocusWhenFlaggedViewReparentedAcrossWidgets) {
  auto [container, child] = AddFocusedReparentableContainer(GetContentsView());
  std::unique_ptr<Widget> child_widget = CreateChildWidget();

  ReparentView(container, child_widget->GetContentsView());

  ExpectDetachedFromWidgetWithBlur(child);
}

TEST_F(FocusManagerReparentingTest,
       ClearsFocusWhenUnflaggedDescendantReparented) {
  // `GetContentsView()` is inside `ClientView`, which sets
  // `kRetainsFocusWhenReparented`. Moving an unflagged child out of
  // `ClientView` into `frame_view()` must still clear focus.
  SimpleTestView* child = AddFocusedTestView(GetContentsView());

  ReparentView(child, GetWidget()->non_client_view()->frame_view());

  ExpectFocusClearedWithSingleBlur();
}

}  // namespace views
